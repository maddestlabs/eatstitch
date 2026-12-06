/* Eatstitch — Shared Antigravity-Style Studio UI & Hybrid Stitch Selection */
(function() {
    'use strict';

    // -------------------------------------------------------------------------
    // 1. Keyboard Focus Isolation (MUST run before Emscripten GLFW init)
    // -------------------------------------------------------------------------
    function isEditableElement(el) {
        if (!el) return false;
        var tag = el.tagName;
        return tag === 'INPUT' || tag === 'TEXTAREA' || tag === 'SELECT' || !!el.isContentEditable;
    }

    ['keydown', 'keyup', 'keypress'].forEach(function(evtName) {
        window.addEventListener(evtName, function(e) {
            var chatInput = document.getElementById('chat-input');
            if (isEditableElement(e.target) || isEditableElement(document.activeElement)) {
                if (evtName === 'keydown' && e.target === chatInput && e.key === 'Enter' && !e.shiftKey && !e.isComposing) {
                    e.preventDefault();
                    e.stopImmediatePropagation();
                    var sendBtn = document.getElementById('btn-chat-send');
                    if (sendBtn && !sendBtn.disabled) sendBtn.click();
                    return;
                }
                // Stop propagation to Emscripten's GLFW window capture listener
                // WITHOUT calling preventDefault(), so Backspace/Delete/Space/Arrows work natively.
                e.stopImmediatePropagation();
            }
        }, true);
    });

    // -------------------------------------------------------------------------
    // 2. Main UI Bootstrapper (called after DOM is ready)
    // -------------------------------------------------------------------------
    function initEatstitchUI() {
        var canvas = document.getElementById('canvas');
        var overlay = document.getElementById('overlay-canvas');
        var overlayCtx = overlay ? overlay.getContext('2d') : null;
        var stagePane = document.getElementById('stage-pane');
        var chatSidebar = document.getElementById('chat-sidebar');
        var resizer = document.getElementById('pane-resizer');
        var inspectorPanel = document.getElementById('inspector-panel');
        var modeBanner = document.getElementById('mode-banner');
        var dropOverlay = document.getElementById('drop-overlay');

        // State
        var toolMode = 'pan'; // 'pan' | 'select'
        var showJumps = true;
        var playing = false;
        var pendingContexts = []; // { id, kind: 'element'|'region'|'jump'|'image', label, data, previewUrl }
        var ctxCounter = 0;
        var dragBox = null; // { x0, y0, x1, y1 } in CSS px relative to overlay
        var currentElements = [];
        var currentProjectId = null;
        var currentProjectName = 'Untitled Design';
        var sessionRestored = false;
        var suppressAutoSave = false;
        var autoSaveTimer = null;

        // ---------------------------------------------------------------------
        // Canvas Sizing (WebGL2/WebGPU + 2D Overlay)
        // ---------------------------------------------------------------------
        function syncCanvasSize() {
            if (!canvas || !stagePane) return;
            var rect = stagePane.getBoundingClientRect();
            var cssW = Math.max(1, rect.width || window.innerWidth);
            var cssH = Math.max(1, rect.height || window.innerHeight);
            var dpr = Math.min(window.devicePixelRatio || 1, 2);
            var w = Math.max(1, Math.floor(cssW * dpr));
            var h = Math.max(1, Math.floor(cssH * dpr));
            if (canvas.width !== w || canvas.height !== h) {
                canvas.width = w;
                canvas.height = h;
            }
            if (overlay && (overlay.width !== w || overlay.height !== h)) {
                overlay.width = w;
                overlay.height = h;
            }
            if (window.Module && window.Module._eatstitch_on_web_resize) {
                window.Module._eatstitch_on_web_resize(w, h);
            }
        }
        window.eatstitchSyncCanvasSize = syncCanvasSize;

        window.addEventListener('resize', syncCanvasSize);
        window.addEventListener('orientationchange', function() {
            requestAnimationFrame(syncCanvasSize);
            setTimeout(syncCanvasSize, 120);
        });
        if (window.visualViewport) {
            window.visualViewport.addEventListener('resize', syncCanvasSize);
        }

        // ---------------------------------------------------------------------
        // Docked Sidebar Resizer & Collapse
        // ---------------------------------------------------------------------
        if (resizer && chatSidebar) {
            var resizing = false;
            resizer.addEventListener('pointerdown', function(e) {
                resizing = true;
                resizer.classList.add('dragging');
                resizer.setPointerCapture(e.pointerId);
            });
            resizer.addEventListener('pointermove', function(e) {
                if (!resizing) return;
                var w = Math.max(300, Math.min(600, window.innerWidth - e.clientX));
                chatSidebar.style.width = w + 'px';
                syncCanvasSize();
            });
            resizer.addEventListener('pointerup', function(e) {
                if (!resizing) return;
                resizing = false;
                resizer.classList.remove('dragging');
                try { resizer.releasePointerCapture(e.pointerId); } catch (_) {}
                syncCanvasSize();
            });
        }

        function setChatOpen(open) {
            if (!chatSidebar) return;
            chatSidebar.classList.toggle('collapsed', !open);
            if (resizer) resizer.classList.toggle('hidden', !open);
            var btnChat = document.getElementById('btn-chat');
            if (btnChat) btnChat.classList.toggle('active', open);
            requestAnimationFrame(syncCanvasSize);
        }

        // ---------------------------------------------------------------------
        // Stats & Elements Inspector Refresh
        // ---------------------------------------------------------------------
        function getCamera() {
            if (!window.Module || !window.Module._eatstitch_get_camera_json || !window.Module.UTF8ToString) return null;
            try {
                return JSON.parse(window.Module.UTF8ToString(window.Module._eatstitch_get_camera_json()));
            } catch (_) {
                return null;
            }
        }

        function refreshElementsList() {
            var listEl = document.getElementById('elements-list');
            if (!listEl) return;
            currentElements = [];
            if (window.Module && window.Module._eatstitch_get_elements_json && window.Module.UTF8ToString) {
                try {
                    currentElements = JSON.parse(window.Module.UTF8ToString(window.Module._eatstitch_get_elements_json()));
                } catch (_) {
                    currentElements = [];
                }
            }
            listEl.innerHTML = '';
            if (currentElements.length === 0) {
                var empty = document.createElement('div');
                empty.style.cssText = 'color:#6c798c;font-size:11.5px;padding:4px 2px;';
                empty.textContent = 'No editable SVG layers loaded.';
                listEl.appendChild(empty);
                return;
            }
            var selectedIds = {};
            pendingContexts.forEach(function(c) {
                if (c.kind === 'element' && c.data && c.data.id) selectedIds[c.data.id] = true;
            });
            currentElements.forEach(function(el) {
                var btn = document.createElement('button');
                var displayName = el.label || el.id || 'unnamed';
                var kindLabel = el.is_group ? ('group · ' + (el.member_count || 1)) : (el.kind || 'fill');
                btn.className = 'element-item' + (selectedIds[el.id] ? ' selected' : '');
                btn.title = 'Click to reference ' + displayName + ' in Gemini Chat';
                btn.innerHTML =
                    '<span class="swatch" style="background:' + (el.color || '#888') + '"></span>' +
                    '<span class="element-name">' + escapeHtml(displayName) + '</span>' +
                    '<span class="element-kind">' + escapeHtml(kindLabel) + '</span>';
                btn.addEventListener('click', function() {
                    toggleElementContext(el);
                });
                listEl.appendChild(btn);
            });
        }

        function refreshStats() {
            var M = window.Module;
            if (!M || !M._eatstitch_get_stitch_count) return;
            var st = M._eatstitch_get_stitch_count();
            var col = M._eatstitch_get_color_count();
            var w = M._eatstitch_get_width_mm().toFixed(1);
            var h = M._eatstitch_get_height_mm().toFixed(1);
            var oob = M._eatstitch_is_out_of_hoop();
            var hasSvg = M._eatstitch_has_svg ? M._eatstitch_has_svg() : 0;

            if (M._eatstitch_get_hoop_preset) {
                document.getElementById('hoop-select').value = String(M._eatstitch_get_hoop_preset());
            }
            document.getElementById('stat-text').textContent =
                st.toLocaleString() + ' stitches · ' + col + ' colors · ' + w + '×' + h + ' mm';
            document.getElementById('hoop-warn').style.display = oob ? 'inline-block' : 'none';
            document.getElementById('btn-save-svg').style.display = hasSvg ? 'inline-flex' : 'none';

            var fillSection = document.getElementById('inspector-fill-section');
            if (fillSection) fillSection.style.display = hasSvg ? 'flex' : 'none';

            var canUndo = M._eatstitch_api_can_undo ? M._eatstitch_api_can_undo() : 0;
            var canRedo = M._eatstitch_api_can_redo ? M._eatstitch_api_can_redo() : 0;
            document.getElementById('btn-undo').disabled = !canUndo;
            document.getElementById('btn-redo').disabled = !canRedo;

            refreshElementsList();

            if (!sessionRestored) {
                sessionRestored = true;
                if (typeof restoreAutoSavedSession === 'function') {
                    restoreAutoSavedSession();
                }
            } else if (!suppressAutoSave && typeof scheduleAutoSave === 'function') {
                scheduleAutoSave();
            }
        }
        window.eatstitchRefreshStats = refreshStats;

        function escapeHtml(s) {
            return String(s).replace(/[&<>"']/g, function(ch) {
                return ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' })[ch];
            });
        }

        // ---------------------------------------------------------------------
        // Tool Mode (Pan vs Hybrid Select / Highlight)
        // ---------------------------------------------------------------------
        function setToolMode(mode) {
            toolMode = mode;
            if (overlay) overlay.classList.toggle('select-mode', mode === 'select');
            if (modeBanner) modeBanner.classList.toggle('visible', mode === 'select');
            var bPan = document.getElementById('tool-pan');
            var bSel = document.getElementById('tool-select');
            if (bPan) bPan.classList.toggle('active', mode === 'pan');
            if (bSel) bSel.classList.toggle('active', mode === 'select');
        }

        document.getElementById('tool-pan').addEventListener('click', function() { setToolMode('pan'); });
        document.getElementById('tool-select').addEventListener('click', function() {
            setToolMode(toolMode === 'select' ? 'pan' : 'select');
        });
        document.getElementById('btn-exit-select').addEventListener('click', function() { setToolMode('pan'); });
        document.getElementById('tool-fit').addEventListener('click', function() {
            if (window.Module && window.Module._eatstitch_reset_camera) window.Module._eatstitch_reset_camera();
        });
        document.getElementById('tool-jumps').addEventListener('click', function() {
            showJumps = !showJumps;
            this.classList.toggle('active', showJumps);
            if (window.Module && window.Module._eatstitch_set_show_jumps) {
                window.Module._eatstitch_set_show_jumps(showJumps ? 1 : 0);
            }
        });

        // Keyboard shortcuts when canvas is focused
        window.addEventListener('keydown', function(e) {
            if ((e.metaKey || e.ctrlKey) && !e.altKey && (e.key === 's' || e.key === 'S')) {
                e.preventDefault();
                if (typeof quickSaveCurrentProject === 'function') quickSaveCurrentProject();
                return;
            }
            if (isEditableElement(e.target) || isEditableElement(document.activeElement)) return;
            if (e.metaKey || e.ctrlKey || e.altKey) return;
            if (e.key === 'v' || e.key === 'V') setToolMode('pan');
            else if (e.key === 's' || e.key === 'S') setToolMode('select');
            else if (e.key === 't' || e.key === 'T') {
                if (typeof openFontModal === 'function') openFontModal();
            }
            else if (e.key === 'Escape') {
                if (typeof closeFontModal === 'function') closeFontModal();
                if (typeof closeProjectsModal === 'function') closeProjectsModal();
                if (toolMode === 'select') setToolMode('pan');
                else if (pendingContexts.length > 0) {
                    pendingContexts = pendingContexts.filter(function(c) { return c.kind === 'image'; });
                    renderContextStrip();
                    refreshElementsList();
                }
            }
        });

        // Blur text fields when clicking canvas
        [canvas, overlay].forEach(function(el) {
            if (!el) return;
            el.addEventListener('pointerdown', function() {
                if (isEditableElement(document.activeElement)) {
                    document.activeElement.blur();
                }
            });
        });

        // ---------------------------------------------------------------------
        // Pending Context Chips (Elements, Regions, Jumps, Images)
        // ---------------------------------------------------------------------
        var contextStrip = document.getElementById('context-strip');

        function addContextItem(item) {
            item.uid = ++ctxCounter;
            pendingContexts.push(item);
            renderContextStrip();
            refreshElementsList();
            setChatOpen(true);
        }

        function removeContextItem(uid) {
            pendingContexts = pendingContexts.filter(function(c) { return c.uid !== uid; });
            renderContextStrip();
            refreshElementsList();

            if (!sessionRestored) {
                sessionRestored = true;
                if (typeof restoreAutoSavedSession === 'function') {
                    restoreAutoSavedSession();
                }
            } else if (!suppressAutoSave && typeof scheduleAutoSave === 'function') {
                scheduleAutoSave();
            }
        }

        function toggleElementContext(el) {
            var existing = pendingContexts.find(function(c) {
                return c.kind === 'element' && c.data && c.data.id === el.id;
            });
            if (existing) {
                removeContextItem(existing.uid);
                return;
            }
            var dims = (el.width_mm && el.height_mm)
                ? (' · ' + el.width_mm.toFixed(1) + '×' + el.height_mm.toFixed(1) + ' mm')
                : '';
            var chipName = el.label ? el.label : ('#' + el.id);
            addContextItem({
                kind: 'element',
                label: chipName + ' (' + el.kind + dims + ')',
                data: el
            });
        }

        function renderContextStrip() {
            if (!contextStrip) return;
            contextStrip.innerHTML = '';
            contextStrip.classList.toggle('has-items', pendingContexts.length > 0);

            pendingContexts.forEach(function(item) {
                var chip = document.createElement('div');
                chip.className = 'ctx-chip kind-' + item.kind;

                if (item.previewUrl) {
                    var img = document.createElement('img');
                    img.src = item.previewUrl;
                    img.alt = item.label;
                    chip.appendChild(img);
                } else {
                    var icon = document.createElement('span');
                    icon.textContent = item.kind === 'element' ? '🎯' : (item.kind === 'jump' ? '✂' : '⬚');
                    chip.appendChild(icon);
                }

                var lbl = document.createElement('span');
                lbl.className = 'ctx-label';
                lbl.textContent = item.label;
                lbl.title = item.label;
                chip.appendChild(lbl);

                if (item.kind === 'image' && item.data && item.data.base64) {
                    var traceBtn = document.createElement('button');
                    traceBtn.className = 'ctx-action';
                    traceBtn.textContent = 'Trace';
                    traceBtn.title = 'Auto-trace this image directly to stitches';
                    traceBtn.addEventListener('click', function(ev) {
                        ev.stopPropagation();
                        var tmp = new Image();
                        tmp.onload = function() {
                            var res = traceImageToStitches(tmp, { max_colors: 5, doc_name: item.label.replace(/\.[^.]+$/, '') });
                            if (res.ok) {
                                appendNotice('Traced ' + item.label + ' → ' + (res.stats ? res.stats.stitch_count : 0) + ' stitches.');
                            } else {
                                appendError('Trace failed: ' + (res.error || 'Unknown error'));
                            }
                        };
                        tmp.src = item.previewUrl;
                    });
                    chip.appendChild(traceBtn);
                }

                var rm = document.createElement('button');
                rm.className = 'ctx-remove';
                rm.textContent = '✕';
                rm.title = 'Remove context';
                rm.addEventListener('click', function(ev) {
                    ev.stopPropagation();
                    removeContextItem(item.uid);
                });
                chip.appendChild(rm);

                contextStrip.appendChild(chip);
            });
        }

        // ---------------------------------------------------------------------
        // Hybrid Select / Region Highlight on Overlay Canvas
        // ---------------------------------------------------------------------
        function captureCroppedCanvasBase64(cssX0, cssY0, cssX1, cssY1) {
            try {
                var rect = canvas.getBoundingClientRect();
                var sx = canvas.width / Math.max(1, rect.width);
                var sy = canvas.height / Math.max(1, rect.height);
                var rx0 = Math.min(cssX0, cssX1) * sx;
                var ry0 = Math.min(cssY0, cssY1) * sy;
                var rx1 = Math.max(cssX0, cssX1) * sx;
                var ry1 = Math.max(cssY0, cssY1) * sy;

                // Include generous context padding around the highlighted box so Gemini sees surroundings
                var pad = Math.max(48, Math.max(rx1 - rx0, ry1 - ry0) * 0.45);
                var cx0 = Math.max(0, Math.floor(rx0 - pad));
                var cy0 = Math.max(0, Math.floor(ry0 - pad));
                var cx1 = Math.min(canvas.width, Math.ceil(rx1 + pad));
                var cy1 = Math.min(canvas.height, Math.ceil(ry1 + pad));
                var cw = Math.max(16, cx1 - cx0);
                var ch = Math.max(16, cy1 - cy0);

                var out = document.createElement('canvas');
                var maxOut = 640;
                var scale = Math.min(1, maxOut / Math.max(cw, ch));
                out.width = Math.max(16, Math.round(cw * scale));
                out.height = Math.max(16, Math.round(ch * scale));
                var ctx = out.getContext('2d');
                ctx.drawImage(canvas, cx0, cy0, cw, ch, 0, 0, out.width, out.height);

                // Draw the user's exact highlight rectangle onto the cropped snapshot
                var bx = (rx0 - cx0) * scale;
                var by = (ry0 - cy0) * scale;
                var bw = (rx1 - rx0) * scale;
                var bh = (ry1 - ry0) * scale;
                ctx.strokeStyle = '#c084fc';
                ctx.lineWidth = 3;
                ctx.strokeRect(bx, by, bw, bh);
                ctx.fillStyle = 'rgba(168, 85, 247, 0.14)';
                ctx.fillRect(bx, by, bw, bh);

                var dataUrl = out.toDataURL('image/jpeg', 0.82);
                return { dataUrl: dataUrl, base64: dataUrl.slice(dataUrl.indexOf(',') + 1), mimeType: 'image/jpeg' };
            } catch (_) {
                return null;
            }
        }

        if (overlay) {
            var selDown = false;
            var selStart = null;

            overlay.addEventListener('pointerdown', function(e) {
                if (toolMode !== 'select') return;
                e.preventDefault();
                var r = overlay.getBoundingClientRect();
                selDown = true;
                selStart = { x: e.clientX - r.left, y: e.clientY - r.top };
                dragBox = { x0: selStart.x, y0: selStart.y, x1: selStart.x, y1: selStart.y };
                try { overlay.setPointerCapture(e.pointerId); } catch (_) {}
            });

            overlay.addEventListener('pointermove', function(e) {
                if (!selDown || !dragBox) return;
                e.preventDefault();
                var r = overlay.getBoundingClientRect();
                dragBox.x1 = e.clientX - r.left;
                dragBox.y1 = e.clientY - r.top;
            });

            overlay.addEventListener('pointerup', function(e) {
                if (!selDown || !dragBox) return;
                e.preventDefault();
                selDown = false;
                try { overlay.releasePointerCapture(e.pointerId); } catch (_) {}

                var r = overlay.getBoundingClientRect();
                var sx = overlay.width / Math.max(1, r.width);
                var sy = overlay.height / Math.max(1, r.height);
                var dx = Math.abs(dragBox.x1 - dragBox.x0);
                var dy = Math.abs(dragBox.y1 - dragBox.y0);
                var box = dragBox;
                dragBox = null;

                var M = window.Module;
                if (!M) return;

                if (dx < 8 && dy < 8) {
                    // Tap-to-pick element or jump stitch
                    if (!M._eatstitch_pick_at_pixel || !M.UTF8ToString) return;
                    var raw = M.UTF8ToString(M._eatstitch_pick_at_pixel(box.x0 * sx, box.y0 * sy));
                    var picked = null;
                    try { picked = JSON.parse(raw); } catch (_) {}
                    if (picked && picked.hit) {
                        if (picked.type === 'element' && picked.element) {
                            toggleElementContext(picked.element);
                        } else if (picked.type === 'jump') {
                            addContextItem({
                                kind: 'jump',
                                label: 'Jump #' + (picked.block_index + 1) + ' (' + picked.length_mm.toFixed(1) + ' mm)',
                                data: picked
                            });
                        }
                    }
                } else {
                    // Dragged Region Highlight
                    if (!M._eatstitch_query_region_pixels || !M.UTF8ToString) return;
                    var rawReg = M.UTF8ToString(M._eatstitch_query_region_pixels(
                        box.x0 * sx, box.y0 * sy, box.x1 * sx, box.y1 * sy));
                    var reg = null;
                    try { reg = JSON.parse(rawReg); } catch (_) {}
                    if (!reg) return;
                    var snap = captureCroppedCanvasBase64(box.x0, box.y0, box.x1, box.y1);
                    var nEl = (reg.elements && reg.elements.length) || 0;
                    var lbl = 'Region ' + reg.width_mm.toFixed(0) + '×' + reg.height_mm.toFixed(0) + ' mm' +
                        (nEl > 0 ? (' · ' + nEl + (nEl === 1 ? ' el' : ' els')) : '');
                    addContextItem({
                        kind: 'region',
                        label: lbl,
                        previewUrl: snap ? snap.dataUrl : null,
                        data: {
                            region: reg,
                            snapshot: snap
                        }
                    });
                }
            });
        }

        // Overlay Render Loop (keeps vector highlights & region boxes synced to camera)
        function mmToOverlayPx(cam, mx, my) {
            return [
                0.5 * cam.vw + (mx - cam.cx) * cam.px_per_mm,
                0.5 * cam.vh + (my - cam.cy) * cam.px_per_mm
            ];
        }

        function drawOverlayFrame() {
            if (overlayCtx && overlay) {
                overlayCtx.clearRect(0, 0, overlay.width, overlay.height);
                var hasVisual = dragBox || pendingContexts.some(function(c) {
                    return c.kind === 'element' || c.kind === 'region' || c.kind === 'jump';
                });
                if (hasVisual) {
                    var cam = getCamera();
                    var dpr = overlay.width / Math.max(1, overlay.getBoundingClientRect().width || overlay.width);

                    if (cam) {
                        pendingContexts.forEach(function(item) {
                            if (item.kind === 'element' && item.data) {
                                var polys = item.data.polylines_world_mm || [];
                                overlayCtx.save();
                                overlayCtx.strokeStyle = '#38bdf8';
                                overlayCtx.lineWidth = 2.5 * dpr;
                                overlayCtx.shadowColor = 'rgba(56, 189, 248, 0.75)';
                                overlayCtx.shadowBlur = 8 * dpr;
                                polys.forEach(function(pl) {
                                    if (pl.length < 2) return;
                                    overlayCtx.beginPath();
                                    var p0 = mmToOverlayPx(cam, pl[0][0], pl[0][1]);
                                    overlayCtx.moveTo(p0[0], p0[1]);
                                    for (var i = 1; i < pl.length; i++) {
                                        var pi = mmToOverlayPx(cam, pl[i][0], pl[i][1]);
                                        overlayCtx.lineTo(pi[0], pi[1]);
                                    }
                                    overlayCtx.stroke();
                                });
                                overlayCtx.restore();
                            } else if (item.kind === 'jump' && item.data && item.data.segment_world_mm) {
                                var seg = item.data.segment_world_mm;
                                var j0 = mmToOverlayPx(cam, seg[0][0], seg[0][1]);
                                var j1 = mmToOverlayPx(cam, seg[1][0], seg[1][1]);
                                overlayCtx.save();
                                overlayCtx.strokeStyle = '#f59e0b';
                                overlayCtx.lineWidth = 3 * dpr;
                                overlayCtx.setLineDash([6 * dpr, 4 * dpr]);
                                overlayCtx.beginPath();
                                overlayCtx.moveTo(j0[0], j0[1]);
                                overlayCtx.lineTo(j1[0], j1[1]);
                                overlayCtx.stroke();
                                overlayCtx.restore();
                            } else if (item.kind === 'region' && item.data && item.data.region && item.data.region.world_bounds_mm) {
                                var wb = item.data.region.world_bounds_mm;
                                var c0 = mmToOverlayPx(cam, wb.min_x, wb.min_y);
                                var c1 = mmToOverlayPx(cam, wb.max_x, wb.max_y);
                                overlayCtx.save();
                                overlayCtx.fillStyle = 'rgba(168, 85, 247, 0.14)';
                                overlayCtx.strokeStyle = '#c084fc';
                                overlayCtx.lineWidth = 2 * dpr;
                                overlayCtx.setLineDash([6 * dpr, 4 * dpr]);
                                overlayCtx.fillRect(c0[0], c0[1], c1[0] - c0[0], c1[1] - c0[1]);
                                overlayCtx.strokeRect(c0[0], c0[1], c1[0] - c0[0], c1[1] - c0[1]);
                                overlayCtx.restore();
                            }
                        });
                    }

                    if (dragBox) {
                        var rect = overlay.getBoundingClientRect();
                        var sx = overlay.width / Math.max(1, rect.width);
                        var sy = overlay.height / Math.max(1, rect.height);
                        var x = Math.min(dragBox.x0, dragBox.x1) * sx;
                        var y = Math.min(dragBox.y0, dragBox.y1) * sy;
                        var w = Math.abs(dragBox.x1 - dragBox.x0) * sx;
                        var h = Math.abs(dragBox.y1 - dragBox.y0) * sy;
                        overlayCtx.save();
                        overlayCtx.fillStyle = 'rgba(168, 85, 247, 0.16)';
                        overlayCtx.strokeStyle = '#c084fc';
                        overlayCtx.lineWidth = 2 * sx;
                        overlayCtx.setLineDash([6 * sx, 4 * sx]);
                        overlayCtx.fillRect(x, y, w, h);
                        overlayCtx.strokeRect(x, y, w, h);
                        overlayCtx.restore();
                    }
                }
            }
            requestAnimationFrame(drawOverlayFrame);
        }
        requestAnimationFrame(drawOverlayFrame);

        // ---------------------------------------------------------------------
        // File Loading, Raster Tracing, & Image Attachments
        // ---------------------------------------------------------------------
        function traceImageToStitches(imgEl, opts) {
            var M = window.Module;
            if (!M || !M._eatstitch_trace_rgba || !imgEl) return { ok: false, error: 'Tracer not ready.' };
            var maxDim = 512;
            var w = imgEl.naturalWidth || imgEl.width;
            var h = imgEl.naturalHeight || imgEl.height;
            if (!w || !h) return { ok: false, error: 'Invalid image dimensions.' };
            if (Math.max(w, h) > maxDim) {
                var sc = maxDim / Math.max(w, h);
                w = Math.max(4, Math.round(w * sc));
                h = Math.max(4, Math.round(h * sc));
            }
            var off = document.createElement('canvas');
            off.width = w;
            off.height = h;
            var ctx = off.getContext('2d');
            ctx.drawImage(imgEl, 0, 0, w, h);
            var imgData = ctx.getImageData(0, 0, w, h).data;
            var ptr = M._malloc(imgData.length);
            M.HEAPU8.set(imgData, ptr);
            var raw = M.ccall('eatstitch_trace_rgba', 'string', ['number', 'number', 'number', 'string'],
                [ptr, w, h, JSON.stringify(opts || {})]);
            M._free(ptr);
            var res = {};
            try { res = JSON.parse(raw); } catch (e) { res = { ok: false, error: raw }; }
            if (res.ok) {
                document.getElementById('sim-slider').value = 1000;
                document.getElementById('sim-pct').textContent = '100%';
                refreshStats();
            }
            return res;
        }

        function attachImageFileToChat(file) {
            if (!file) return;
            var reader = new FileReader();
            reader.onload = function() {
                var dataUrl = reader.result;
                var comma = dataUrl.indexOf(',');
                var base64 = comma >= 0 ? dataUrl.slice(comma + 1) : '';
                var mime = file.type || 'image/png';
                addContextItem({
                    kind: 'image',
                    label: file.name || 'image.png',
                    previewUrl: dataUrl,
                    data: { mimeType: mime, base64: base64, name: file.name || 'image.png' }
                });
            };
            reader.readAsDataURL(file);
        }

        function deriveProjectNameFromFile(filename) {
            var base = String(filename || '').replace(/^.*[\\/]/, '').replace(/\.[^.]+$/, '').trim();
            return base || 'Untitled Design';
        }

        function detectEmbroideryFormat(filename, bytes) {
            var lower = String(filename || '').toLowerCase();
            if (lower.endsWith('.svg')) return 'svg';
            if (lower.endsWith('.pes') || lower.endsWith('.pec')) return 'pes';
            // Fallback to magic header sniffing (useful on iOS when extensions are missing/altered)
            if (bytes && bytes.length >= 4) {
                var h0 = bytes[0], h1 = bytes[1], h2 = bytes[2], h3 = bytes[3];
                if (h0 === 0x23 && h1 === 0x50 && h2 === 0x45 && (h3 === 0x53 || h3 === 0x43)) {
                    return 'pes'; // #PES or #PEC
                }
                var headLen = Math.min(bytes.length, 512);
                var headStr = '';
                for (var i = 0; i < headLen; i++) headStr += String.fromCharCode(bytes[i]);
                if (/<svg[\s>]/i.test(headStr) || /<\?xml/i.test(headStr)) {
                    return 'svg';
                }
            }
            return null;
        }

        function loadEmbroideryBytes(bytes, format) {
            var M = window.Module;
            if (!M || !bytes || bytes.length === 0) return false;
            var ptr = M._malloc(bytes.length);
            M.HEAPU8.set(bytes, ptr);
            var ok = (format === 'svg')
                ? M._eatstitch_load_svg_from_web(ptr, bytes.length)
                : M._eatstitch_load_pes_from_web(ptr, bytes.length);
            M._free(ptr);
            return !!ok;
        }

        function loadFileObject(f, preferAttachChat) {
            if (!f) return;
            var lower = (f.name || '').toLowerCase();
            var isRasterImg = lower.endsWith('.png') || lower.endsWith('.jpg') || lower.endsWith('.jpeg') || lower.endsWith('.webp') ||
                (f.type && f.type.indexOf('image/') === 0 && !lower.endsWith('.svg') && f.type !== 'image/svg+xml');
            if (isRasterImg) {
                if (preferAttachChat) {
                    attachImageFileToChat(f);
                    return;
                }
                // Even on canvas drop, attach to chat with one-click Trace so we don't clobber an open design accidentally
                attachImageFileToChat(f);
                appendNotice('Attached "' + f.name + '" to chat — prompt Gemini with it or click Trace on the chip.');
                return;
            }
            var M = window.Module;
            if (!M) return;
            f.arrayBuffer().then(function(buf) {
                var bytes = new Uint8Array(buf);
                var format = detectEmbroideryFormat(f.name, bytes);
                if (!format) {
                    appendError('Unsupported file "' + (f.name || 'file') + '". Please choose a .svg, .pes, .pec, or PNG/JPG/WEBP image.');
                    return;
                }
                var ok = loadEmbroideryBytes(bytes, format);
                if (ok) {
                    currentProjectId = null;
                    currentProjectName = deriveProjectNameFromFile(f.name);
                    pendingContexts = pendingContexts.filter(function(c) { return c.kind === 'image'; });
                    renderContextStrip();
                    document.getElementById('sim-slider').value = 1000;
                    document.getElementById('sim-pct').textContent = '100%';
                    refreshStats();
                    appendNotice('Opened "' + f.name + '" (' + format.toUpperCase() + ').');
                } else {
                    appendError('Could not load "' + (f.name || 'file') + '" as a valid ' + format.toUpperCase() + ' embroidery file.');
                }
            }).catch(function(err) {
                appendError('Failed to read file: ' + (err && err.message ? err.message : String(err)));
            });
        }

        document.getElementById('file-input').addEventListener('change', function(e) {
            loadFileObject(e.target.files[0], false);
            e.target.value = '';
        });
        document.getElementById('chat-image-input').addEventListener('change', function(e) {
            for (var i = 0; i < e.target.files.length; i++) {
                attachImageFileToChat(e.target.files[i]);
            }
            e.target.value = '';
        });

        // Global Drag & Drop
        var dragDepth = 0;
        var composerBox = document.getElementById('composer-box');
        window.addEventListener('dragenter', function(e) {
            e.preventDefault();
            dragDepth++;
            if (dropOverlay) dropOverlay.classList.add('visible');
        });
        window.addEventListener('dragover', function(e) {
            e.preventDefault();
            if (composerBox && chatSidebar && chatSidebar.contains(e.target)) {
                composerBox.classList.add('drag-over');
            } else if (composerBox) {
                composerBox.classList.remove('drag-over');
            }
        });
        window.addEventListener('dragleave', function(e) {
            e.preventDefault();
            dragDepth = Math.max(0, dragDepth - 1);
            if (dragDepth === 0) {
                if (dropOverlay) dropOverlay.classList.remove('visible');
                if (composerBox) composerBox.classList.remove('drag-over');
            }
        });
        window.addEventListener('drop', function(e) {
            e.preventDefault();
            dragDepth = 0;
            if (dropOverlay) dropOverlay.classList.remove('visible');
            if (composerBox) composerBox.classList.remove('drag-over');
            if (e.dataTransfer && e.dataTransfer.files && e.dataTransfer.files.length > 0) {
                var droppedInChat = chatSidebar && chatSidebar.contains(e.target);
                for (var i = 0; i < e.dataTransfer.files.length; i++) {
                    loadFileObject(e.dataTransfer.files[i], droppedInChat);
                }
            }
        });

        // ---------------------------------------------------------------------
        // Topbar, Inspector, Playback, & Touch Pan/Zoom Controls
        // ---------------------------------------------------------------------
        document.getElementById('hoop-select').addEventListener('change', function(e) {
            if (window.Module && window.Module._eatstitch_set_hoop_preset) {
                window.Module._eatstitch_set_hoop_preset(parseInt(e.target.value, 10));
                refreshStats();
            }
        });

        document.getElementById('btn-inspector').addEventListener('click', function() {
            if (!inspectorPanel) return;
            var open = inspectorPanel.classList.toggle('open');
            this.classList.toggle('active', open);
            if (open) refreshElementsList();
        });

        document.getElementById('btn-chat').addEventListener('click', function() {
            var isCollapsed = chatSidebar.classList.contains('collapsed');
            setChatOpen(isCollapsed);
            if (isCollapsed && !(localStorage.getItem(KEY_STORAGE) || '')) {
                settingsEl.classList.add('open');
            }
        });
        document.getElementById('btn-chat-close').addEventListener('click', function() {
            setChatOpen(false);
        });

        document.getElementById('btn-undo').addEventListener('click', function() {
            if (window.Module && window.Module._eatstitch_api_undo && window.Module._eatstitch_api_undo()) {
                refreshStats();
                appendNotice('Undid last edit.');
            }
        });
        document.getElementById('btn-redo').addEventListener('click', function() {
            if (window.Module && window.Module._eatstitch_api_redo && window.Module._eatstitch_api_redo()) {
                refreshStats();
                appendNotice('Redid edit.');
            }
        });

        function applyFillParams() {
            if (!window.Module || !window.Module._eatstitch_update_fill_params) return;
            var sp = parseInt(document.getElementById('inp-spacing').value, 10) / 100.0;
            var ang = parseFloat(document.getElementById('inp-angle').value);
            var len = parseInt(document.getElementById('inp-len').value, 10) / 10.0;
            var ul = document.getElementById('inp-underlay').checked ? 1 : 0;
            document.getElementById('val-spacing').textContent = sp.toFixed(2) + ' mm';
            document.getElementById('val-angle').textContent = Math.round(ang) + '°';
            document.getElementById('val-len').textContent = len.toFixed(1) + ' mm';
            window.Module._eatstitch_update_fill_params(sp, ang, len, ul);
            refreshStats();
        }
        ['inp-spacing', 'inp-angle', 'inp-len', 'inp-underlay'].forEach(function(id) {
            var el = document.getElementById(id);
            if (el) el.addEventListener('change', applyFillParams);
        });

        document.getElementById('btn-play').addEventListener('click', function() {
            playing = !playing;
            this.textContent = playing ? '⏸' : '▶';
            if (window.Module && window.Module._eatstitch_set_sim_playing) {
                window.Module._eatstitch_set_sim_playing(playing ? 1 : 0);
            }
        });
        document.getElementById('sim-slider').addEventListener('input', function(e) {
            var v = parseInt(e.target.value, 10) / 1000.0;
            playing = false;
            document.getElementById('btn-play').textContent = '▶';
            document.getElementById('sim-pct').textContent = Math.round(v * 100) + '%';
            if (window.Module && window.Module._eatstitch_set_sim_playing) window.Module._eatstitch_set_sim_playing(0);
            if (window.Module && window.Module._eatstitch_set_sim_progress) window.Module._eatstitch_set_sim_progress(v);
        });

        function isIOSDevice() {
            var ua = navigator.userAgent || '';
            return /iPad|iPhone|iPod/.test(ua) || (navigator.platform === 'MacIntel' && navigator.maxTouchPoints > 1);
        }

        function sanitizeExportStem(name) {
            var s = String(name || 'eatstitch_design').trim().replace(/[^a-zA-Z0-9._-]+/g, '_').replace(/^_+|_+$/g, '');
            return s || 'eatstitch_design';
        }

        function triggerDownload(ptr, sz, filename, mime) {
            if (!ptr || sz <= 0 || !window.Module) return;
            var copy = new Uint8Array(window.Module.HEAPU8.subarray(ptr, ptr + sz));
            var fallbackDownload = function() {
                var url = URL.createObjectURL(new Blob([copy], { type: mime }));
                var a = document.createElement('a');
                a.href = url;
                a.download = filename;
                a.click();
                setTimeout(function() { URL.revokeObjectURL(url); }, 1000);
            };
            // On iOS/iPadOS, prefer the native Share sheet ("Save to Files", AirDrop, Artspira) when supported
            if (isIOSDevice() && navigator.share && typeof File === 'function') {
                try {
                    var shareFile = new File([copy], filename, { type: mime });
                    if (!navigator.canShare || navigator.canShare({ files: [shareFile] })) {
                        navigator.share({ files: [shareFile], title: filename }).catch(function(err) {
                            if (err && err.name === 'AbortError') return;
                            fallbackDownload();
                        });
                        return;
                    }
                } catch (_) {
                    // Fall through to standard blob download
                }
            }
            fallbackDownload();
        }
        document.getElementById('btn-export-pes').addEventListener('click', function() {
            var M = window.Module;
            if (!M || !M._eatstitch_export_pes_size) return;
            var sz = M._eatstitch_export_pes_size();
            triggerDownload(M._eatstitch_export_pes_data(), sz, sanitizeExportStem(currentProjectName) + '.pes', 'application/octet-stream');
        });
        document.getElementById('btn-save-svg').addEventListener('click', function() {
            var M = window.Module;
            if (!M || !M._eatstitch_export_svg_size) return;
            var sz = M._eatstitch_export_svg_size();
            triggerDownload(M._eatstitch_export_svg_data(), sz, sanitizeExportStem(currentProjectName) + '.svg', 'image/svg+xml');
        });

        // iPadOS Touch Pan & Pinch-Zoom on Canvas (when in Pan mode)
        (function setupTouchGestures() {
            var lastTouches = [];
            canvas.addEventListener('touchstart', function(e) {
                if (toolMode === 'select') return;
                e.preventDefault();
                lastTouches = Array.prototype.slice.call(e.touches);
            }, { passive: false });
            canvas.addEventListener('touchmove', function(e) {
                if (toolMode === 'select' || !window.Module) return;
                e.preventDefault();
                var cur = Array.prototype.slice.call(e.touches);
                var rect = canvas.getBoundingClientRect();
                var sx = canvas.width / Math.max(1, rect.width);
                var sy = canvas.height / Math.max(1, rect.height);
                if (cur.length === 1 && lastTouches.length === 1) {
                    var dx = (cur[0].clientX - lastTouches[0].clientX) * sx;
                    var dy = (cur[0].clientY - lastTouches[0].clientY) * sy;
                    if (window.Module._eatstitch_pan_touch) window.Module._eatstitch_pan_touch(dx, dy);
                } else if (cur.length >= 2 && lastTouches.length >= 2) {
                    var d0 = Math.hypot(lastTouches[1].clientX - lastTouches[0].clientX, lastTouches[1].clientY - lastTouches[0].clientY);
                    var d1 = Math.hypot(cur[1].clientX - cur[0].clientX, cur[1].clientY - cur[0].clientY);
                    if (d0 > 8 && d1 > 8) {
                        var cx = ((cur[0].clientX + cur[1].clientX) * 0.5 - rect.left) * sx;
                        var cy = ((cur[0].clientY + cur[1].clientY) * 0.5 - rect.top) * sy;
                        if (window.Module._eatstitch_zoom_touch) window.Module._eatstitch_zoom_touch(d1 / d0, cx, cy);
                    }
                }
                lastTouches = cur;
            }, { passive: false });
            canvas.addEventListener('touchend', function(e) {
                lastTouches = Array.prototype.slice.call(e.touches);
            }, { passive: false });
        })();

        // ---------------------------------------------------------------------
        // 3. Gemini Embroidery Copilot (Antigravity-Style Chat)
        // ---------------------------------------------------------------------
        var KEY_STORAGE = 'eatstitch_gemini_api_key';
        var MODEL_STORAGE = 'eatstitch_gemini_model';
        var IMAGE_MODEL_STORAGE = 'eatstitch_gemini_image_model';
        var MODELS_CACHE_STORAGE = 'eatstitch_gemini_models_cache';
        var VISION_STORAGE = 'eatstitch_gemini_vision';

        var DEFAULT_MODELS = [
            'gemini-2.5-flash',
            'gemini-2.5-pro',
            'gemini-3-flash-preview',
            'gemini-3-pro-preview'
        ];

        var SYSTEM_INSTRUCTION =
            'You are Eatstitch Copilot, an expert machine embroidery digitizer for Brother sewing/embroidery machines. ' +
            'You operate on the live Ink/Stitch-compatible vector SVG document via the provided function tools, AND you have a `generate_concept_art` tool powered by Nano Banana for flat-color embroidery illustration and stylized typography. ' +
            'ROUTING RULE (CRITICAL): Whenever the user asks to draw, illustrate, design, create, or generate artwork, animals, characters, mascots, flowers, logos, emblems, patches, or visual scenes — ' +
            'OR asks for stylized, decorative, artistic, or custom-font lettering/typography (e.g. handwritten, sketchy, Olde English, frosty/icy, graffiti, bubbly, ornate drop caps, or graphical text effects) — ' +
            'OR asks to visually edit/refine a previous concept image — ALWAYS call `generate_concept_art`! NEVER try to assemble illustrations or stylized fonts out of primitive `add_shape`/`add_path`/`add_text` calls. ' +
            'Use SVG stitch tools (`set_stitch_params`, `set_thread_color`, `delete_elements`, `transform_elements`, `fit_to_hoop`, `optimize_stitch_order`, `add_border`, `add_text`, `add_shape`) for editing existing stitches, adding plain/clean standard utility lettering or simple borders, fixing jumps, or adjusting stitch density/underlay. ' +
            'The user may attach specific selected stitch elements (by ID), highlighted canvas regions (with mm bounds and cropped previews), ' +
            'jump stitches, or reference images — always honor those exact references! ' +
            'Always call get_document_summary or diagnose_design first when unsure about existing element IDs or hoop dimensions. ' +
            'Keep stitch physics safe: avoid dense fills under 0.18 mm row spacing, keep designs inside the active hoop, ' +
            'and summarize changes concisely in millimeters and stitch counts.';

        var EMBROIDERY_STYLE_GUARDRAILS =
            'STRICT EMBROIDERY PATCH REQUIREMENTS: bold flat-color 2D vector enamel-pin / embroidered patch artwork; ' +
            'use at most 5 solid flat thread colors with sharp crisp edges and chunky stitchable shapes (thick bold strokes, no thin hairlines, no tiny speckles or dust); ' +
            'pure solid white background (#FFFFFF) with generous margin around the centered subject; ' +
            'if typography or lettering is included, render it with bold thick readable strokes suitable for machine embroidery; ' +
            'NO gradients, NO shading, NO drop shadows, NO halftone, NO photorealistic fabric or 3D thread texture.';

        var DEFAULT_COMPOSER_PLACEHOLDER = 'Ask Gemini to edit stitches, drop an image, or select an area with 🎯...';
        var FORCE_ART_COMPOSER_PLACEHOLDER = '🎨 Nano Banana mode (one-shot): describe artwork or stylized text edit...';

        var settingsEl = document.getElementById('chat-settings');
        var messagesEl = document.getElementById('chat-messages');
        var composerBox = document.getElementById('composer-box');
        var inputEl = document.getElementById('chat-input');
        var sendBtn = document.getElementById('btn-chat-send');
        var keyDot = document.getElementById('chat-key-dot');
        var keyInput = document.getElementById('inp-gemini-key');
        var modelSel = document.getElementById('sel-gemini-model');
        var msgModelSel = document.getElementById('sel-msg-model');
        var customModelInput = document.getElementById('inp-gemini-model-custom');
        var imageModelSel = document.getElementById('sel-gemini-image-model');
        var visionChk = document.getElementById('chk-gemini-vision');
        var visionPillBtn = document.getElementById('btn-toggle-vision');
        var forceArtPillBtn = document.getElementById('btn-force-art');
        var addMenu = document.getElementById('add-context-menu');

        var chatHistory = [];
        var turnRecords = [];
        var lastConceptImage = null;
        var busy = false;
        var visionEnabled = false;
        var forceArtNext = false;

        function populateModelSelects(models, activeModel) {
            var list = Array.isArray(models) && models.length > 0 ? models.slice() : DEFAULT_MODELS.slice();
            if (activeModel && list.indexOf(activeModel) === -1 && activeModel !== '__custom__') {
                list.unshift(activeModel);
            }
            // Settings default model select
            modelSel.innerHTML = '';
            list.forEach(function(m) {
                var o = document.createElement('option');
                o.value = m;
                o.textContent = m;
                modelSel.appendChild(o);
            });
            var customOpt = document.createElement('option');
            customOpt.value = '__custom__';
            customOpt.textContent = 'Custom model ID...';
            modelSel.appendChild(customOpt);
            modelSel.value = activeModel || list[0];
            customModelInput.style.display = 'none';

            // Per-message composer model pill
            msgModelSel.innerHTML = '';
            list.forEach(function(m) {
                var o = document.createElement('option');
                o.value = m;
                o.textContent = m;
                msgModelSel.appendChild(o);
            });
            msgModelSel.value = activeModel || list[0];
        }

        function getDefaultModel() {
            if (modelSel.value === '__custom__') {
                return customModelInput.value.trim() || 'gemini-2.5-flash';
            }
            return modelSel.value || 'gemini-2.5-flash';
        }

        function getActiveMessageModel() {
            return msgModelSel.value || getDefaultModel();
        }

        function syncVisionUI(val) {
            visionEnabled = !!val;
            if (visionChk) visionChk.checked = visionEnabled;
            if (visionPillBtn) visionPillBtn.classList.toggle('active', visionEnabled);
        }

        function syncForceArtUI(val) {
            forceArtNext = !!val;
            if (forceArtPillBtn) {
                forceArtPillBtn.classList.toggle('active', forceArtNext);
                forceArtPillBtn.setAttribute('aria-pressed', forceArtNext ? 'true' : 'false');
            }
            if (composerBox) composerBox.classList.toggle('force-art-active', forceArtNext);
            if (inputEl) {
                inputEl.placeholder = forceArtNext ? FORCE_ART_COMPOSER_PLACEHOLDER : DEFAULT_COMPOSER_PLACEHOLDER;
            }
        }

        function loadPrefs() {
            var k = localStorage.getItem(KEY_STORAGE) || '';
            var m = localStorage.getItem(MODEL_STORAGE) || 'gemini-2.5-flash';
            var im = localStorage.getItem(IMAGE_MODEL_STORAGE) || 'gemini-2.5-flash-image';
            var v = localStorage.getItem(VISION_STORAGE) === '1';
            var cachedModels = null;
            try { cachedModels = JSON.parse(localStorage.getItem(MODELS_CACHE_STORAGE) || 'null'); } catch (_) {}
            keyInput.value = k;
            populateModelSelects(cachedModels, m);
            imageModelSel.value = im;
            syncVisionUI(v);
            keyDot.classList.toggle('ready', k.length > 0);
            return { key: k, model: m, imageModel: im, vision: v };
        }
        loadPrefs();

        modelSel.addEventListener('change', function() {
            customModelInput.style.display = (modelSel.value === '__custom__') ? 'block' : 'none';
            if (modelSel.value !== '__custom__') {
                msgModelSel.value = modelSel.value;
            }
        });

        visionPillBtn.addEventListener('click', function() {
            syncVisionUI(!visionEnabled);
            localStorage.setItem(VISION_STORAGE, visionEnabled ? '1' : '0');
        });

        if (forceArtPillBtn) {
            forceArtPillBtn.addEventListener('click', function() {
                syncForceArtUI(!forceArtNext);
                if (forceArtNext && inputEl) inputEl.focus();
            });
        }

        // Auto-grow composer textarea
        inputEl.addEventListener('input', function() {
            this.style.height = 'auto';
            this.style.height = Math.min(132, Math.max(36, this.scrollHeight)) + 'px';
        });

        // Paste image directly into composer
        inputEl.addEventListener('paste', function(e) {
            var items = e.clipboardData && e.clipboardData.items;
            if (!items) return;
            for (var i = 0; i < items.length; i++) {
                if (items[i].type && items[i].type.indexOf('image/') === 0) {
                    var file = items[i].getAsFile();
                    if (file) {
                        e.preventDefault();
                        attachImageFileToChat(file);
                    }
                }
            }
        });

        // "+" Add Context Menu
        document.getElementById('btn-add-context').addEventListener('click', function(e) {
            e.stopPropagation();
            addMenu.classList.toggle('open');
        });
        document.addEventListener('click', function(e) {
            if (addMenu && !addMenu.contains(e.target) && e.target.id !== 'btn-add-context') {
                addMenu.classList.remove('open');
            }
        });
        document.getElementById('menu-attach-image').addEventListener('click', function() {
            addMenu.classList.remove('open');
            document.getElementById('chat-image-input').click();
        });
        document.getElementById('menu-select-stitch').addEventListener('click', function() {
            addMenu.classList.remove('open');
            setToolMode('select');
        });
        document.getElementById('menu-attach-snapshot').addEventListener('click', function() {
            addMenu.classList.remove('open');
            var b64 = captureCanvasBase64();
            if (!b64) return;
            addContextItem({
                kind: 'image',
                label: 'Canvas Snapshot',
                previewUrl: 'data:image/jpeg;base64,' + b64,
                data: { mimeType: 'image/jpeg', base64: b64, name: 'canvas_snapshot.jpg' }
            });
        });

        // Message UI Helpers
        function appendNotice(text, opts) {
            var div = document.createElement('div');
            div.className = 'chat-notice';
            var span = document.createElement('span');
            span.textContent = text;
            div.appendChild(span);
            if (opts && typeof opts.revertToDepth === 'number') {
                var btnRev = document.createElement('button');
                btnRev.className = 'notice-revert-btn';
                btnRev.textContent = '↺ Revert';
                btnRev.title = 'Revert design back to before this action';
                btnRev.addEventListener('click', function() {
                    var M = window.Module;
                    if (M && M._eatstitch_api_rollback_to_depth) {
                        M._eatstitch_api_rollback_to_depth(opts.revertToDepth);
                        refreshStats();
                        btnRev.remove();
                        span.textContent = text + ' (reverted)';
                    }
                });
                div.appendChild(btnRev);
            }
            messagesEl.appendChild(div);
            messagesEl.scrollTop = messagesEl.scrollHeight;
            return div;
        }

        function appendError(text) {
            var div = document.createElement('div');
            div.className = 'chat-msg error';
            div.textContent = text;
            messagesEl.appendChild(div);
            messagesEl.scrollTop = messagesEl.scrollHeight;
            return div;
        }

        function copyTextWithFeedback(text, btn) {
            if (!navigator.clipboard) return;
            navigator.clipboard.writeText(text || '').then(function() {
                var orig = btn.textContent;
                btn.textContent = 'Copied ✓';
                setTimeout(function() { btn.textContent = orig; }, 1200);
            });
        }

        function appendUserTurn(text, attachments) {
            var turn = document.createElement('div');
            turn.className = 'chat-turn user';

            var bubble = document.createElement('div');
            bubble.className = 'chat-bubble';

            if (attachments && attachments.length > 0) {
                var attWrap = document.createElement('div');
                attWrap.className = 'msg-attachments';
                attachments.forEach(function(att) {
                    var chip = document.createElement('span');
                    chip.className = 'msg-att-chip';
                    if (att.previewUrl) {
                        var im = document.createElement('img');
                        im.src = att.previewUrl;
                        chip.appendChild(im);
                    }
                    var sp = document.createElement('span');
                    sp.textContent = att.label;
                    chip.appendChild(sp);
                    attWrap.appendChild(chip);
                });
                bubble.appendChild(attWrap);
            }

            var txt = document.createElement('div');
            txt.textContent = text;
            bubble.appendChild(txt);
            turn.appendChild(bubble);

            var actions = document.createElement('div');
            actions.className = 'msg-actions';
            var btnCopy = document.createElement('button');
            btnCopy.textContent = 'Copy';
            btnCopy.addEventListener('click', function() { copyTextWithFeedback(text, btnCopy); });
            var btnEdit = document.createElement('button');
            btnEdit.textContent = 'Reuse';
            btnEdit.title = 'Load this prompt back into the input box';
            btnEdit.addEventListener('click', function() {
                inputEl.value = text;
                inputEl.focus();
                inputEl.dispatchEvent(new Event('input'));
            });
            actions.appendChild(btnCopy);
            actions.appendChild(btnEdit);
            turn.appendChild(actions);

            messagesEl.appendChild(turn);
            messagesEl.scrollTop = messagesEl.scrollHeight;
            return turn;
        }

        function createAssistantTurn(modelName) {
            var turn = document.createElement('div');
            turn.className = 'chat-turn assistant';

            var traceEl = document.createElement('div');
            traceEl.className = 'tool-trace';
            traceEl.style.display = 'none';
            var traceHeader = document.createElement('div');
            traceHeader.className = 'tool-trace-header';
            var traceList = document.createElement('div');
            traceList.className = 'tool-trace-list';
            traceHeader.addEventListener('click', function() {
                traceEl.classList.toggle('expanded');
            });
            traceEl.appendChild(traceHeader);
            traceEl.appendChild(traceList);
            turn.appendChild(traceEl);

            var bubble = document.createElement('div');
            bubble.className = 'chat-bubble';
            bubble.textContent = 'Thinking...';
            turn.appendChild(bubble);

            var actions = document.createElement('div');
            actions.className = 'msg-actions';
            var btnCopy = document.createElement('button');
            btnCopy.textContent = 'Copy';
            btnCopy.addEventListener('click', function() { copyTextWithFeedback(bubble.textContent, btnCopy); });
            actions.appendChild(btnCopy);

            var modelTag = document.createElement('span');
            modelTag.className = 'msg-model-tag';
            modelTag.textContent = modelName || '';
            actions.appendChild(modelTag);
            turn.appendChild(actions);

            messagesEl.appendChild(turn);
            messagesEl.scrollTop = messagesEl.scrollHeight;

            var toolCount = 0;
            return {
                turnEl: turn,
                bubbleEl: bubble,
                actionsEl: actions,
                addToolLog: function(line) {
                    toolCount++;
                    traceEl.style.display = 'block';
                    traceHeader.textContent = '⚙ ' + toolCount + (toolCount === 1 ? ' tool call' : ' tool calls') + ' ▸';
                    var row = document.createElement('div');
                    row.textContent = line;
                    traceList.appendChild(row);
                    messagesEl.scrollTop = messagesEl.scrollHeight;
                },
                attachRollback: function(opts) {
                    var btnRb = document.createElement('button');
                    btnRb.className = 'btn-rollback';
                    btnRb.textContent = '↺ Rollback';
                    btnRb.title = 'Revert design and chat back to before this turn';
                    btnRb.addEventListener('click', function() {
                        if (opts.mutatedDesign && window.Module && window.Module._eatstitch_api_rollback_to_depth) {
                            window.Module._eatstitch_api_rollback_to_depth(opts.beforeDepth);
                            refreshStats();
                        }
                        if ('prevConceptImage' in opts) {
                            lastConceptImage = opts.prevConceptImage;
                        }
                        // Remove this user turn, assistant turn, and ALL subsequent messages/cards from DOM
                        var startNode = (opts.userTurnEl && opts.userTurnEl.parentNode === messagesEl)
                            ? opts.userTurnEl
                            : turn;
                        while (startNode) {
                            var next = startNode.nextSibling;
                            startNode.remove();
                            startNode = next;
                        }
                        if (typeof opts.historyLenBefore === 'number' && opts.historyLenBefore < chatHistory.length) {
                            chatHistory = chatHistory.slice(0, opts.historyLenBefore);
                        }
                        if (opts.promptText && !inputEl.value.trim()) {
                            inputEl.value = opts.promptText;
                            inputEl.dispatchEvent(new Event('input'));
                            inputEl.focus();
                        }
                    });
                    actions.insertBefore(btnRb, actions.firstChild);
                }
            };
        }

        // Settings & Header Buttons
        document.getElementById('btn-chat-settings').addEventListener('click', function() {
            settingsEl.classList.toggle('open');
        });
        document.getElementById('btn-chat-clear').addEventListener('click', function() {
            chatHistory = [];
            turnRecords = [];
            lastConceptImage = null;
            messagesEl.innerHTML = '';
            appendNotice('New conversation started.');
        });
        document.getElementById('btn-save-key').addEventListener('click', function() {
            var k = keyInput.value.trim();
            var m = getDefaultModel();
            var im = imageModelSel.value || 'gemini-2.5-flash-image';
            localStorage.setItem(KEY_STORAGE, k);
            localStorage.setItem(MODEL_STORAGE, m);
            localStorage.setItem(IMAGE_MODEL_STORAGE, im);
            localStorage.setItem(VISION_STORAGE, visionChk.checked ? '1' : '0');
            syncVisionUI(visionChk.checked);
            populateModelSelects(JSON.parse(localStorage.getItem(MODELS_CACHE_STORAGE) || 'null'), m);
            keyDot.classList.toggle('ready', k.length > 0);
            if (k) {
                settingsEl.classList.remove('open');
                appendNotice('Saved key · Default model: ' + m);
            }
        });
        document.getElementById('btn-clear-key').addEventListener('click', function() {
            localStorage.removeItem(KEY_STORAGE);
            keyInput.value = '';
            keyDot.classList.remove('ready');
            appendNotice('Saved API key cleared.');
        });
        document.getElementById('btn-refresh-models').addEventListener('click', async function() {
            var k = keyInput.value.trim() || (localStorage.getItem(KEY_STORAGE) || '');
            if (!k) {
                appendError('Enter your Gemini API key first to fetch available models.');
                return;
            }
            var btn = this;
            btn.disabled = true;
            try {
                var r = await fetch('https://generativelanguage.googleapis.com/v1beta/models?key=' + encodeURIComponent(k));
                var d = await r.json();
                if (!r.ok) throw new Error((d && d.error && d.error.message) || ('HTTP ' + r.status));
                var names = (d.models || [])
                    .filter(function(m) {
                        return m.name && m.name.indexOf('gemini') !== -1 &&
                            Array.isArray(m.supportedGenerationMethods) &&
                            m.supportedGenerationMethods.indexOf('generateContent') !== -1;
                    })
                    .map(function(m) { return m.name.replace(/^models\//, ''); })
                    .sort()
                    .reverse();
                if (names.length > 0) {
                    localStorage.setItem(MODELS_CACHE_STORAGE, JSON.stringify(names));
                    populateModelSelects(names, getDefaultModel());
                    appendNotice('Loaded ' + names.length + ' Gemini models.');
                }
            } catch (err) {
                appendError('Failed to list models: ' + (err && err.message ? err.message : String(err)));
            } finally {
                btn.disabled = false;
            }
        });

        document.querySelectorAll('.chat-chip').forEach(function(chip) {
            chip.addEventListener('click', function() {
                inputEl.value = chip.getAttribute('data-prompt');
                sendCurrentPrompt(false);
            });
        });

        function getFunctionDeclarations() {
            var M = window.Module;
            var decls = [];
            if (M && M._eatstitch_api_declarations_json && M.UTF8ToString) {
                try {
                    decls = JSON.parse(M.UTF8ToString(M._eatstitch_api_declarations_json()));
                } catch (_) {
                    decls = [];
                }
            }
            decls.push({
                name: 'generate_concept_art',
                description:
                    'Generate or visually refine flat-color 2D embroidery concept artwork or stylized typography using the Nano Banana image model, ' +
                    'and show it to the user with Trace to Stitches, Append to Design, & Trace + AI Digitize buttons. ' +
                    'ALWAYS use this instead of add_shape/add_path/add_text whenever the user asks to draw, illustrate, create, or design ' +
                    'artwork, animals, characters, mascots, flowers, logos, emblems, patches, or stylized/handwritten/custom-font/graphical text, ' +
                    'or to visually edit the previous concept image.',
                parameters: {
                    type: 'OBJECT',
                    properties: {
                        prompt: {
                            type: 'STRING',
                            description: 'Detailed visual description of the flat-color embroidery artwork or stylized lettering to generate, or the visual edit to apply.'
                        },
                        refine_previous: {
                            type: 'BOOLEAN',
                            description: 'True when editing/refining the active previous concept image; false to generate a brand-new concept from scratch.'
                        }
                    },
                    required: ['prompt']
                }
            });
            decls.push({
                name: 'add_inkstitch_font_text',
                description:
                    'Insert crisp pre-digitized Ink/Stitch satin or running-stitch embroidery lettering using a real bundled font pack. ' +
                    'Use this for clean satin names, monograms, small lettering (5–25 mm), serif/script/handwritten embroidery fonts. ' +
                    'Available font_id values: "small_font" (tiny satin 4–15 mm), "geneva_simple" (clean sans satin 10–20 mm), ' +
                    '"violin_serif" (condensed serif satin 22–34 mm), "learning_curve" (running-stitch script 14–32 mm), ' +
                    '"emilio_20" (bold uppercase display monogram satin 34–68 mm), "chicken_scratch" (handwritten satin 18–28 mm).',
                parameters: {
                    type: 'OBJECT',
                    properties: {
                        font_id: {
                            type: 'STRING',
                            description: 'One of: small_font, geneva_simple, violin_serif, learning_curve, emilio_20, chicken_scratch'
                        },
                        text: { type: 'STRING', description: 'Exact lettering text to embroider.' },
                        height_mm: { type: 'NUMBER', description: 'Target letter height in physical mm.' },
                        color: { type: 'STRING', description: 'Thread color hex (#RRGGBB) or Brother thread name.' },
                        over_element_id: { type: 'STRING', description: 'Optional element ID to center the text over.' }
                    },
                    required: ['font_id', 'text']
                }
            });
            return decls;
        }

        function captureCanvasBase64() {
            try {
                var dataUrl = canvas.toDataURL('image/jpeg', 0.74);
                var idx = dataUrl.indexOf(',');
                return idx >= 0 ? dataUrl.slice(idx + 1) : null;
            } catch (_) {
                return null;
            }
        }

        // Concept Art Card (Nano Banana)
        function appendConceptCard(mimeType, base64, promptLabel) {
            var card = document.createElement('div');
            card.className = 'concept-card';

            var img = document.createElement('img');
            img.src = 'data:' + mimeType + ';base64,' + base64;
            img.alt = promptLabel || 'Embroidery concept';
            card.appendChild(img);

            var actions = document.createElement('div');
            actions.className = 'concept-actions';

            var colorSel = document.createElement('select');
            [3, 4, 5, 6, 7].forEach(function(n) {
                var o = document.createElement('option');
                o.value = String(n);
                o.textContent = n + ' colors';
                if (n === 5) o.selected = true;
                colorSel.appendChild(o);
            });
            actions.appendChild(colorSel);

            var btnTrace = document.createElement('button');
            btnTrace.textContent = 'Trace to Stitches';
            btnTrace.addEventListener('click', function() {
                var M = window.Module;
                var beforeDepth = (M && M._eatstitch_api_undo_depth) ? M._eatstitch_api_undo_depth() : 0;
                var res = traceImageToStitches(img, {
                    max_colors: parseInt(colorSel.value, 10) || 5,
                    doc_name: 'Nano Banana Concept'
                });
                if (res.ok) {
                    appendNotice('Traced ' + (res.created_ids ? res.created_ids.length : 0) +
                        ' layers · ' + (res.stats ? res.stats.stitch_count : 0) + ' stitches.',
                        { revertToDepth: beforeDepth });
                } else {
                    appendError('Trace failed: ' + (res.error || 'Unknown error'));
                }
            });
            actions.appendChild(btnTrace);

            var btnAppend = document.createElement('button');
            btnAppend.textContent = 'Append to Design';
            btnAppend.title = 'Trace and layer onto the current design without replacing existing stitches';
            btnAppend.addEventListener('click', function() {
                var M = window.Module;
                var beforeDepth = (M && M._eatstitch_api_undo_depth) ? M._eatstitch_api_undo_depth() : 0;
                var res = traceImageToStitches(img, {
                    max_colors: parseInt(colorSel.value, 10) || 5,
                    append_to_existing: true,
                    doc_name: 'Nano Banana Overlay'
                });
                if (res.ok) {
                    appendNotice('Appended ' + (res.created_ids ? res.created_ids.length : 0) +
                        ' layers · ' + (res.stats ? res.stats.stitch_count : 0) + ' total stitches.',
                        { revertToDepth: beforeDepth });
                } else {
                    appendError('Append trace failed: ' + (res.error || 'Unknown error'));
                }
            });
            actions.appendChild(btnAppend);

            var btnDigitize = document.createElement('button');
            btnDigitize.className = 'btn-accent';
            btnDigitize.textContent = 'Trace + AI Digitize';
            btnDigitize.addEventListener('click', function() {
                var res = traceImageToStitches(img, {
                    max_colors: parseInt(colorSel.value, 10) || 5,
                    doc_name: 'Nano Banana Concept'
                });
                if (!res.ok) {
                    appendError('Trace failed: ' + (res.error || 'Unknown error'));
                    return;
                }
                appendNotice('Traced ' + (res.created_ids ? res.created_ids.length : 0) + ' layers — running AI digitizing pass...');
                var thinNote = (res.thin_outline_ids && res.thin_outline_ids.length > 0)
                    ? (' Candidate thin outline layers: ' + JSON.stringify(res.thin_outline_ids) + '.')
                    : '';
                inputEl.value =
                    'I just auto-traced this concept image into embroidery layers (' + JSON.stringify(res.layers || []) + ').' +
                    thinNote +
                    ' Please inspect the design (diagnose_design), optimize stitch order to reduce jump stitches, ' +
                    'convert any obvious thin outline layers to bean/running stitch if appropriate, ensure it fits the active hoop, ' +
                    'and summarize the digitized result.';
                sendCurrentPrompt(true);
            });
            actions.appendChild(btnDigitize);

            var btnNew = document.createElement('button');
            btnNew.textContent = 'New Concept';
            btnNew.addEventListener('click', function() {
                lastConceptImage = null;
                appendNotice('Concept reference cleared.');
            });
            actions.appendChild(btnNew);

            card.appendChild(actions);
            messagesEl.appendChild(card);
            messagesEl.scrollTop = messagesEl.scrollHeight;
        }

        function buildEmbroideryArtPrompt(artPrompt, mode) {
            if (mode === 'attached') {
                return 'Create bold flat-color 2D vector embroidery concept artwork based on the attached image(s): ' +
                    artPrompt + '. ' + EMBROIDERY_STYLE_GUARDRAILS;
            }
            if (mode === 'canvas') {
                return 'Based on the current embroidery design shown in the attached canvas snapshot, apply this visual edit: ' +
                    artPrompt + '. Output ONLY the clean flat-color 2D vector embroidery artwork on a pure solid white background (#FFFFFF) — ' +
                    'do NOT include the dark app viewport, background grid, or hoop ring. ' + EMBROIDERY_STYLE_GUARDRAILS;
            }
            if (mode === 'refine') {
                return 'Edit this flat-color embroidery concept artwork: ' + artPrompt + '. ' + EMBROIDERY_STYLE_GUARDRAILS;
            }
            return 'Bold flat-color 2D vector embroidery patch artwork of: ' + artPrompt + '. ' + EMBROIDERY_STYLE_GUARDRAILS;
        }

        async function runConceptArtTool(artPrompt, refinePrevious, attachedImages, key, extraOpts) {
            var opts = extraOpts || {};
            var imageModel = imageModelSel.value || localStorage.getItem(IMAGE_MODEL_STORAGE) || 'gemini-2.5-flash-image';
            var parts = [];
            if (attachedImages && attachedImages.length > 0) {
                attachedImages.forEach(function(att) {
                    parts.push({ inlineData: { mimeType: att.data.mimeType, data: att.data.base64 } });
                });
                parts.push({ text: buildEmbroideryArtPrompt(artPrompt, 'attached') });
            } else if (opts.canvasRef && opts.canvasRef.base64) {
                parts.push({ inlineData: { mimeType: opts.canvasRef.mimeType || 'image/jpeg', data: opts.canvasRef.base64 } });
                parts.push({ text: buildEmbroideryArtPrompt(artPrompt, 'canvas') });
            } else if (refinePrevious && lastConceptImage) {
                parts.push({ inlineData: { mimeType: lastConceptImage.mimeType, data: lastConceptImage.base64 } });
                parts.push({ text: buildEmbroideryArtPrompt(artPrompt, 'refine') });
            } else {
                parts.push({ text: buildEmbroideryArtPrompt(artPrompt, 'fresh') });
            }

            var endpoint = 'https://generativelanguage.googleapis.com/v1beta/models/' +
                encodeURIComponent(imageModel) + ':generateContent?key=' + encodeURIComponent(key);

            var resp = await fetch(endpoint, {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({
                    contents: [{ role: 'user', parts: parts }],
                    generationConfig: { responseModalities: ['IMAGE', 'TEXT'] }
                })
            });
            var data = await resp.json();
            if (!resp.ok) {
                return { ok: false, error: (data && data.error && data.error.message) || ('HTTP ' + resp.status) };
            }

            var cand = data.candidates && data.candidates[0];
            var outParts = (cand && cand.content && cand.content.parts) || [];
            var imgData = null;
            for (var i = 0; i < outParts.length; i++) {
                if (outParts[i].inlineData && outParts[i].inlineData.data) {
                    imgData = {
                        mimeType: outParts[i].inlineData.mimeType || 'image/png',
                        base64: outParts[i].inlineData.data
                    };
                }
            }
            if (!imgData) {
                return { ok: false, error: 'Image model did not return an image. Check Nano Banana Art Model in ⚙ Settings.' };
            }

            lastConceptImage = imgData;
            appendConceptCard(imgData.mimeType, imgData.base64, artPrompt);
            return {
                ok: true,
                model: imageModel,
                message: 'Flat-color concept artwork generated and displayed to the user with Trace to Stitches and Trace + AI Digitize buttons.'
            };
        }

        async function sendCurrentPrompt(forceVision) {
            if (busy) return;
            var text = inputEl.value.trim();
            if (!text && pendingContexts.length === 0) return;

            var key = localStorage.getItem(KEY_STORAGE) || keyInput.value.trim();
            if (!key) {
                settingsEl.classList.add('open');
                appendError('Enter and save your Gemini API key in ⚙ Settings to start chatting.');
                return;
            }

            var activeModel = getActiveMessageModel();
            var useForceArt = forceArtNext;
            if (forceArtNext) syncForceArtUI(false);
            var attachedNow = pendingContexts.slice();
            var attachedImages = attachedNow.filter(function(c) { return c.kind === 'image'; });
            var displayPrompt = text || 'Please inspect the attached context.';
            var prevConceptSnapshot = lastConceptImage;

            inputEl.value = '';
            inputEl.style.height = '36px';
            pendingContexts = [];
            renderContextStrip();
            refreshElementsList();

            var userTurnEl = appendUserTurn((useForceArt ? '🎨 ' : '') + displayPrompt, attachedNow);
            var imageModelName = imageModelSel.value || localStorage.getItem(IMAGE_MODEL_STORAGE) || 'gemini-2.5-flash-image';
            var assistantUI = createAssistantTurn(useForceArt ? imageModelName : activeModel);
            turnRecords.push(userTurnEl, assistantUI.turnEl);

            busy = true;
            sendBtn.disabled = true;

            // One-shot Forced Nano Banana mode: bypass text-tool routing and call image model directly
            if (useForceArt) {
                var MForce = window.Module;
                var beforeDepthForce = (MForce && MForce._eatstitch_api_undo_depth) ? MForce._eatstitch_api_undo_depth() : 0;
                var historyLenForce = chatHistory.length;
                try {
                    assistantUI.bubbleEl.textContent = 'Generating flat-color embroidery artwork via Nano Banana...';
                    var regionRefs = attachedNow
                        .filter(function(c) { return c.kind === 'region' && c.data && c.data.snapshot && c.data.snapshot.base64; })
                        .map(function(c) { return { data: c.data.snapshot }; });
                    var directImages = attachedImages.length > 0 ? attachedImages : regionRefs;
                    var hasElementsSelected = attachedNow.some(function(c) { return c.kind === 'element'; });
                    var looksLikeEdit = /\b(change|edit|make|replace|turn|restyle|restylize|update|modify|convert|add|remove|swap|frost|icy|handwritten|sketchy|olde?\s+english)\b/i.test(displayPrompt);
                    var canvasRef = null;
                    if (directImages.length === 0 && !lastConceptImage && (visionEnabled || hasElementsSelected || looksLikeEdit)) {
                        var snapB64 = captureCanvasBase64();
                        if (snapB64) canvasRef = { mimeType: 'image/jpeg', base64: snapB64 };
                    }
                    var artRes = await runConceptArtTool(
                        displayPrompt,
                        !!lastConceptImage && directImages.length === 0,
                        directImages,
                        key,
                        { canvasRef: canvasRef }
                    );
                    assistantUI.addToolLog('nano_banana (forced)' + (artRes.ok ? ' ✓' : ' ✗'));
                    if (!artRes.ok) {
                        throw new Error(artRes.error || 'Nano Banana image generation failed.');
                    }
                    var forceReply = 'Generated flat-color embroidery concept via Nano Banana — use Trace to Stitches, Append to Design, or Trace + AI Digitize above.';
                    chatHistory.push({ role: 'user', parts: [{ text: '[Forced Nano Banana visual request] ' + displayPrompt }] });
                    chatHistory.push({ role: 'model', parts: [{ text: forceReply }] });
                    assistantUI.attachRollback({
                        userTurnEl: userTurnEl,
                        beforeDepth: beforeDepthForce,
                        mutatedDesign: false,
                        prevConceptImage: prevConceptSnapshot,
                        historyLenBefore: historyLenForce,
                        promptText: text
                    });
                    assistantUI.bubbleEl.textContent = forceReply;
                } catch (err) {
                    chatHistory = chatHistory.slice(0, historyLenForce);
                    assistantUI.turnEl.remove();
                    appendError('Nano Banana error: ' + (err && err.message ? err.message : String(err)));
                } finally {
                    busy = false;
                    sendBtn.disabled = false;
                    messagesEl.scrollTop = messagesEl.scrollHeight;
                }
                return;
            }

            // Build structured context preamble + multimodal image parts from attached chips
            var contextLines = [];
            var imageParts = [];
            if (lastConceptImage) {
                contextLines.push('- Active concept artwork exists in chat (set refine_previous=true in generate_concept_art if the user wants to visually edit it).');
            }
            attachedNow.forEach(function(item) {
                if (item.kind === 'element' && item.data) {
                    contextLines.push(
                        '- Selected SVG Element: id="' + item.data.id + '", kind=' + item.data.kind +
                        ', color=' + item.data.color +
                        ', svg_bounds_mm=' + JSON.stringify(item.data.svg_bounds_mm || {})
                    );
                } else if (item.kind === 'jump' && item.data) {
                    contextLines.push(
                        '- Selected Jump Stitch: block_index=' + item.data.block_index +
                        ', stitch_index=' + item.data.stitch_index +
                        ', length_mm=' + item.data.length_mm.toFixed(1)
                    );
                } else if (item.kind === 'region' && item.data && item.data.region) {
                    var reg = item.data.region;
                    var ids = (reg.elements || []).map(function(e) { return e.id; });
                    contextLines.push(
                        '- Highlighted Canvas Region (highlighted in violet in attached cropped image): ' +
                        'svg_bounds_mm=' + JSON.stringify(reg.svg_bounds_mm || reg.world_bounds_mm) +
                        ', intersecting_element_ids=' + JSON.stringify(ids) +
                        ', jump_count_in_region=' + (reg.jump_count || 0)
                    );
                    if (item.data.snapshot && item.data.snapshot.base64) {
                        imageParts.push({
                            inlineData: {
                                mimeType: item.data.snapshot.mimeType,
                                data: item.data.snapshot.base64
                            }
                        });
                    }
                } else if (item.kind === 'image' && item.data && item.data.base64) {
                    contextLines.push('- Attached Reference Image: "' + item.data.name + '"');
                    imageParts.push({
                        inlineData: {
                            mimeType: item.data.mimeType,
                            data: item.data.base64
                        }
                    });
                }
            });

            var fullPromptText = displayPrompt;
            if (contextLines.length > 0) {
                fullPromptText = '[USER ATTACHED CONTEXT]\n' + contextLines.join('\n') + '\n\n[USER REQUEST]\n' + displayPrompt;
            }

            var userParts = [{ text: fullPromptText }].concat(imageParts);
            if (visionEnabled || forceVision === true) {
                var b64 = captureCanvasBase64();
                if (b64) {
                    userParts.push({ inlineData: { mimeType: 'image/jpeg', data: b64 } });
                }
            }

            // Keep chatHistory strictly valid for Gemini's turn-ordering rules:
            // - Must start on a normal user prompt turn (never a model turn or functionResponse turn).
            // - Must end on a completed model text turn before appending a new user turn.
            function isNormalUserTurn(entry) {
                if (!entry || entry.role !== 'user' || !Array.isArray(entry.parts)) return false;
                return !entry.parts.some(function(p) { return p && p.functionResponse; });
            }
            function isModelFunctionCallTurn(entry) {
                if (!entry || entry.role !== 'model' || !Array.isArray(entry.parts)) return false;
                return entry.parts.some(function(p) { return p && p.functionCall; });
            }
            function sanitizeChatHistory() {
                // Drop any trailing incomplete exchange (e.g. orphaned user turn or unanswered functionCall)
                while (chatHistory.length > 0) {
                    var last = chatHistory[chatHistory.length - 1];
                    if (last && last.role === 'model' && !isModelFunctionCallTurn(last)) break;
                    chatHistory.pop();
                }
                // Trim from the front only at clean normal-user-turn boundaries
                while (chatHistory.length > 24) {
                    var nextUserIdx = -1;
                    for (var idx = 1; idx < chatHistory.length; idx++) {
                        if (isNormalUserTurn(chatHistory[idx])) {
                            nextUserIdx = idx;
                            break;
                        }
                    }
                    if (nextUserIdx > 0) {
                        chatHistory = chatHistory.slice(nextUserIdx);
                    } else {
                        break;
                    }
                }
                while (chatHistory.length > 0 && !isNormalUserTurn(chatHistory[0])) {
                    chatHistory.shift();
                }
            }

            sanitizeChatHistory();
            var historyLenBefore = chatHistory.length;
            chatHistory.push({ role: 'user', parts: userParts });

            var M = window.Module;
            var beforeDepth = (M && M._eatstitch_api_undo_depth) ? M._eatstitch_api_undo_depth() : 0;
            if (M && M._eatstitch_api_begin_transaction) M._eatstitch_api_begin_transaction();

            var decls = getFunctionDeclarations();
            var endpoint = 'https://generativelanguage.googleapis.com/v1beta/models/' +
                encodeURIComponent(activeModel) + ':generateContent?key=' + encodeURIComponent(key);

            var generatedArtThisTurn = false;
            try {
                var finalReply = '';
                var endedOnModelText = false;
                for (var round = 0; round < 8; round++) {
                    var resp = await fetch(endpoint, {
                        method: 'POST',
                        headers: { 'Content-Type': 'application/json' },
                        body: JSON.stringify({
                            contents: chatHistory,
                            systemInstruction: { parts: [{ text: SYSTEM_INSTRUCTION }] },
                            tools: [{ functionDeclarations: decls }],
                            generationConfig: { temperature: 0.25 }
                        })
                    });
                    var data = await resp.json();
                    if (!resp.ok) throw new Error((data && data.error && data.error.message) || ('HTTP ' + resp.status));

                    var cand = data.candidates && data.candidates[0];
                    var content = cand && cand.content;
                    var parts = (content && content.parts) || [];
                    if (content && parts.length > 0) {
                        if (!content.role) content.role = 'model';
                        chatHistory.push(content);
                    }

                    var fnResponses = [];
                    var textChunks = [];
                    for (var i = 0; i < parts.length; i++) {
                        if (parts[i].text) textChunks.push(parts[i].text);
                        if (parts[i].functionCall) {
                            var fc = parts[i].functionCall;
                            var parsedRes = {};
                            if (fc.name === 'generate_concept_art') {
                                assistantUI.bubbleEl.textContent = 'Generating flat-color embroidery concept...';
                                var artArgs = fc.args || {};
                                parsedRes = await runConceptArtTool(
                                    artArgs.prompt || displayPrompt,
                                    !!artArgs.refine_previous,
                                    attachedImages,
                                    key
                                );
                                if (parsedRes.ok) generatedArtThisTurn = true;
                                assistantUI.addToolLog('generate_concept_art' + (parsedRes.ok ? ' ✓' : ' ✗'));
                            } else if (fc.name === 'add_inkstitch_font_text') {
                                assistantUI.bubbleEl.textContent = 'Loading Ink/Stitch font glyphs...';
                                var fArgs = fc.args || {};
                                parsedRes = await insertInkstitchFontText(
                                    fArgs.font_id || 'geneva_simple',
                                    {
                                        text: fArgs.text || '',
                                        height_mm: fArgs.height_mm || 14,
                                        color: fArgs.color || '#1e3a8a',
                                        over_element_id: fArgs.over_element_id || '',
                                        id_prefix: 'font_' + (fArgs.font_id || 'text')
                                    }
                                );
                                var fInfo = parsedRes.stats ? (' · ' + parsedRes.stats.stitch_count + ' stitches') : '';
                                assistantUI.addToolLog('add_inkstitch_font_text (' + (fArgs.font_id || 'geneva_simple') + ')' + (parsedRes.ok ? ' ✓' : ' ✗') + fInfo);
                            } else {
                                var rawRes = M.ccall('eatstitch_api_call', 'string', ['string', 'string'],
                                    [fc.name, JSON.stringify(fc.args || {})]);
                                try { parsedRes = JSON.parse(rawRes); } catch (_) { parsedRes = { raw: rawRes }; }
                                var stInfo = parsedRes.stats ? (' · ' + parsedRes.stats.stitch_count + ' stitches') : '';
                                assistantUI.addToolLog(fc.name + (parsedRes.ok ? ' ✓' : ' ✗') + stInfo);
                            }
                            fnResponses.push({
                                functionResponse: { name: fc.name, response: parsedRes }
                            });
                        }
                    }

                    if (fnResponses.length === 0) {
                        finalReply = textChunks.join('\n') || 'Done.';
                        endedOnModelText = true;
                        break;
                    }
                    chatHistory.push({ role: 'user', parts: fnResponses });
                }

                // If we hit the round cap right after pushing functionResponses, close the turn cleanly
                // so the next user message never follows a functionResponse turn directly.
                if (!endedOnModelText) {
                    var fallbackMsg = finalReply || (generatedArtThisTurn
                        ? 'Generated concept artwork above — tap Trace + AI Digitize or tell me what to refine.'
                        : 'Completed embroidery updates.');
                    chatHistory.push({ role: 'model', parts: [{ text: fallbackMsg }] });
                    finalReply = fallbackMsg;
                }

                if (M && M._eatstitch_api_commit_transaction) M._eatstitch_api_commit_transaction();
                var afterDepth = (M && M._eatstitch_api_undo_depth) ? M._eatstitch_api_undo_depth() : beforeDepth;
                var mutatedDesign = afterDepth > beforeDepth;
                assistantUI.attachRollback({
                    userTurnEl: userTurnEl,
                    beforeDepth: beforeDepth,
                    mutatedDesign: mutatedDesign,
                    prevConceptImage: prevConceptSnapshot,
                    historyLenBefore: historyLenBefore,
                    promptText: text
                });
                assistantUI.bubbleEl.textContent = finalReply || (generatedArtThisTurn ? 'Generated concept artwork above — tap Trace + AI Digitize or tell me what to refine.' : 'Completed embroidery updates.');
                refreshStats();
            } catch (err) {
                // Roll back chatHistory to before this failed turn so future turns are never poisoned
                chatHistory = chatHistory.slice(0, historyLenBefore);
                if (M && M._eatstitch_api_rollback_transaction) M._eatstitch_api_rollback_transaction();
                assistantUI.turnEl.remove();
                appendError('Gemini error: ' + (err && err.message ? err.message : String(err)));
                refreshStats();
            } finally {
                busy = false;
                sendBtn.disabled = false;
                messagesEl.scrollTop = messagesEl.scrollHeight;
            }
        }

        sendBtn.addEventListener('click', function() { sendCurrentPrompt(false); });

        // ---------------------------------------------------------------------
        // 4. Ink/Stitch Pre-Digitized Font Studio (Live Visual Font Picker)
        // ---------------------------------------------------------------------
        var fontModal = document.getElementById('font-modal');
        var fontToolBtn = document.getElementById('tool-fonts');
        var fontCloseBtn = document.getElementById('btn-font-close');
        var fontTextInp = document.getElementById('inp-font-text');
        var fontHeightInp = document.getElementById('inp-font-height');
        var fontHeightVal = document.getElementById('val-font-height');
        var fontColorInp = document.getElementById('inp-font-color');
        var fontArcSel = document.getElementById('sel-font-arc');
        var fontArcRadiusInp = document.getElementById('inp-font-arc-radius');
        var fontArcRadiusVal = document.getElementById('val-font-arc-radius');
        var fontReplaceChk = document.getElementById('chk-font-replace');
        var fontUploadBtn = document.getElementById('btn-font-upload');
        var fontUploadInp = document.getElementById('inp-font-upload');
        var fontGalleryEl = document.getElementById('font-gallery');

        function getCurrentFontArcRadiusMm() {
            var mode = fontArcSel ? parseInt(fontArcSel.value, 10) : 0;
            if (!mode) return 0;
            var r = fontArcRadiusInp ? (parseFloat(fontArcRadiusInp.value) || 40) : 40;
            return mode * r;
        }

        var fontBaseUrl = './fonts/';
        var fontManifest = null;
        var fontCache = {};

        async function loadFontManifest() {
            if (fontManifest) return fontManifest;
            var candidates = ['./fonts/', '../fonts/'];
            for (var i = 0; i < candidates.length; i++) {
                try {
                    var resp = await fetch(candidates[i] + 'manifest.json');
                    if (resp.ok) {
                        fontManifest = await resp.json();
                        fontBaseUrl = candidates[i];
                        return fontManifest;
                    }
                } catch (_) {}
            }
            throw new Error('Could not load Ink/Stitch font manifest (./fonts/manifest.json).');
        }

        function parseFontGlyphsForPreview(rawSvg) {
            var parser = new DOMParser();
            var doc = parser.parseFromString(rawSvg, 'image/svg+xml');
            var glyphs = {};
            var allGroups = doc.getElementsByTagName('g');
            for (var i = 0; i < allGroups.length; i++) {
                var g = allGroups[i];
                var lbl = g.getAttribute('inkscape:label') || g.getAttributeNS('http://www.inkscape.org/namespaces/inkscape', 'label') || '';
                if (lbl.indexOf('GlyphLayer-') === 0 && lbl.length > 11) {
                    var ch = lbl.slice(11);
                    var paths = [];
                    var pNodes = g.getElementsByTagName('path');
                    for (var j = 0; j < pNodes.length; j++) {
                        var pn = pNodes[j];
                        var d = pn.getAttribute('d');
                        if (!d) continue;
                        var st = (pn.getAttribute('style') || '').toLowerCase();
                        var isSatin = (pn.getAttribute('inkstitch:satin_column') ||
                            pn.getAttributeNS('http://inkstitch.org/namespace', 'satin_column') || '').toLowerCase() === 'true';
                        var isDashed = st.indexOf('stroke-dasharray') >= 0 && st.indexOf('stroke-dasharray:none') < 0 && st.indexOf('stroke-dasharray: none') < 0;
                        paths.push({ d: d, isSatin: isSatin, isDashed: isDashed });
                    }
                    glyphs[ch] = paths;
                }
            }
            return glyphs;
        }

        async function loadFontPackage(fontId) {
            if (fontCache[fontId]) return fontCache[fontId];
            await loadFontManifest();
            var entry = (fontManifest || []).find(function(f) { return f.id === fontId; });
            var svgName = (entry && entry.svg) ? entry.svg : 'ltr.svg';
            var results = await Promise.all([
                fetch(fontBaseUrl + fontId + '/font.json'),
                fetch(fontBaseUrl + fontId + '/' + svgName)
            ]);
            if (!results[0].ok || !results[1].ok) {
                throw new Error('Failed to load Ink/Stitch font "' + fontId + '".');
            }
            var rawJson = await results[0].text();
            var rawSvg = await results[1].text();
            var meta = JSON.parse(rawJson.replace(/^\uFEFF/, ''));
            var pkg = {
                id: fontId,
                entry: entry || { id: fontId, name: meta.name || fontId },
                meta: meta,
                rawJson: rawJson,
                rawSvg: rawSvg,
                glyphs: parseFontGlyphsForPreview(rawSvg)
            };
            fontCache[fontId] = pkg;
            return pkg;
        }

        async function insertInkstitchFontText(fontId, opts) {
            var M = window.Module;
            if (!M || !M._eatstitch_add_inkstitch_text) {
                return { ok: false, error: 'Ink/Stitch font engine is not ready yet.' };
            }
            try {
                var pkg = await loadFontPackage(fontId);
                var raw = M.ccall('eatstitch_add_inkstitch_text', 'string',
                    ['string', 'string', 'string'],
                    [pkg.rawJson, pkg.rawSvg, JSON.stringify(opts || {})]);
                var res = {};
                try { res = JSON.parse(raw); } catch (_) { res = { ok: false, error: raw }; }
                if (res.ok) {
                    document.getElementById('sim-slider').value = 1000;
                    document.getElementById('sim-pct').textContent = '100%';
                    refreshStats();
                }
                return res;
            } catch (err) {
                return { ok: false, error: err && err.message ? err.message : String(err) };
            }
        }

        function renderFontPreviewInto(container, pkg, rawText, colorHex, arcRadiusMm, heightMm) {
            var meta = pkg.meta || {};
            var text = (rawText || '').trim() || 'Hello!';
            if (meta.letter_case === 'upper') text = text.toUpperCase();
            else if (meta.letter_case === 'lower') text = text.toLowerCase();

            var advMap = meta.horiz_adv_x || {};
            var kernMap = meta.kerning_pairs || {};
            var defAdv = meta.horiz_adv_x_default || 30;
            var spAdv = meta.horiz_adv_x_space || 25;
            var leading = meta.leading || 60;
            var kPxToMm = 25.4 / 96.0;
            var metaSize = Math.max(1.0, meta.size || 15.0);
            var hMm = Math.max(3.0, heightMm || metaSize);
            var unitToMm = kPxToMm * Math.min(4.0, Math.max(0.25, hMm / metaSize));
            var arcR = arcRadiusMm || 0;
            var useArc = Math.abs(arcR) >= 6.0;

            var ns = 'http://www.w3.org/2000/svg';
            var svg = document.createElementNS(ns, 'svg');
            svg.setAttribute('preserveAspectRatio', 'xMidYMid meet');
            var rootG = document.createElementNS(ns, 'g');
            svg.appendChild(rootG);

            var lines = text.split('\n');
            var strokeW = Math.max(1.2, metaSize * 0.14);

            for (var li = 0; li < lines.length; li++) {
                var chars = Array.from(lines[li]);
                var placed = [];
                var cx = 0;
                var prev = '';
                for (var i = 0; i < chars.length; i++) {
                    var ch = chars[i];
                    if (ch === ' ') { cx += spAdv; prev = ''; continue; }
                    if (prev) {
                        var kVal = kernMap[prev + ' ' + ch];
                        if (typeof kVal === 'number') cx -= kVal;
                    }
                    var glyphPaths = pkg.glyphs[ch];
                    if (!glyphPaths && ch.length === 1) {
                        var alt = (ch === ch.toUpperCase()) ? ch.toLowerCase() : ch.toUpperCase();
                        glyphPaths = pkg.glyphs[alt];
                    }
                    var adv = (typeof advMap[ch] === 'number') ? advMap[ch] : defAdv;
                    if (glyphPaths && glyphPaths.length > 0) {
                        placed.push({ paths: glyphPaths, x: cx, adv: adv });
                    }
                    cx += adv;
                    prev = ch;
                }

                var lineW = cx;
                var lineY = li * leading;
                var rUnits = Math.abs(arcR) / Math.max(unitToMm, 1e-4);

                for (var pi = 0; pi < placed.length; pi++) {
                    var pg = placed[pi];
                    var gg = document.createElementNS(ns, 'g');
                    if (!useArc) {
                        gg.setAttribute('transform', 'translate(' + pg.x.toFixed(2) + ',' + lineY.toFixed(2) + ')');
                    } else {
                        var halfAdv = 0.5 * pg.adv;
                        var sU = (pg.x + halfAdv) - 0.5 * lineW;
                        if (arcR > 0) {
                            var Ru = Math.max(20, rUnits - lineY);
                            var th = sU / Ru;
                            var px = Ru * Math.sin(th);
                            var py = Ru * (1 - Math.cos(th)) + lineY;
                            var rotDeg = th * 180 / Math.PI;
                            gg.setAttribute('transform',
                                'translate(' + px.toFixed(2) + ',' + py.toFixed(2) + ') rotate(' + rotDeg.toFixed(2) + ') translate(' + (-halfAdv).toFixed(2) + ',0)');
                        } else {
                            var Ru2 = Math.max(20, rUnits + lineY);
                            var th2 = sU / Ru2;
                            var px2 = Ru2 * Math.sin(th2);
                            var py2 = -Ru2 * (1 - Math.cos(th2)) + lineY;
                            var rotDeg2 = -th2 * 180 / Math.PI;
                            gg.setAttribute('transform',
                                'translate(' + px2.toFixed(2) + ',' + py2.toFixed(2) + ') rotate(' + rotDeg2.toFixed(2) + ') translate(' + (-halfAdv).toFixed(2) + ',0)');
                        }
                    }
                    for (var j = 0; j < pg.paths.length; j++) {
                        var gp = pg.paths[j];
                        if (gp.isDashed && !gp.isSatin) continue;
                        var pEl = document.createElementNS(ns, 'path');
                        pEl.setAttribute('d', gp.d);
                        pEl.setAttribute('fill', 'none');
                        pEl.setAttribute('stroke', colorHex);
                        pEl.setAttribute('stroke-width', gp.isSatin ? (strokeW * 1.15).toFixed(2) : strokeW.toFixed(2));
                        pEl.setAttribute('stroke-linecap', 'round');
                        pEl.setAttribute('stroke-linejoin', 'round');
                        gg.appendChild(pEl);
                    }
                    rootG.appendChild(gg);
                }
            }

            container.innerHTML = '';
            container.appendChild(svg);
            try {
                var bb = rootG.getBBox();
                if (bb && bb.width > 0.1 && bb.height > 0.1) {
                    var pad = Math.max(bb.width, bb.height) * 0.08 + strokeW * 1.5;
                    svg.setAttribute('viewBox',
                        (bb.x - pad).toFixed(2) + ' ' +
                        (bb.y - pad).toFixed(2) + ' ' +
                        (bb.width + pad * 2).toFixed(2) + ' ' +
                        (bb.height + pad * 2).toFixed(2));
                }
            } catch (_) {}
        }

        function refreshFontGalleryPreviews() {
            if (!fontGalleryEl || !fontManifest) return;
            var text = fontTextInp ? fontTextInp.value : 'Hello!';
            var hMm = fontHeightInp ? (parseFloat(fontHeightInp.value) || 14) : 14;
            var colorHex = fontColorInp ? fontColorInp.value : '#1e3a8a';
            var arcR = getCurrentFontArcRadiusMm();
            if (fontHeightVal) fontHeightVal.textContent = hMm + ' mm';
            if (fontArcRadiusInp) fontArcRadiusInp.disabled = (arcR === 0);
            if (fontArcRadiusVal) {
                fontArcRadiusVal.textContent = (arcR === 0) ? 'Straight' : ('R ' + Math.abs(arcR) + ' mm');
            }

            fontManifest.forEach(function(item) {
                var card = fontGalleryEl.querySelector('.font-card[data-font-id="' + item.id + '"]');
                if (!card) return;
                var badge = card.querySelector('.font-badge');
                if (badge) {
                    var inRange = (hMm >= item.min_mm - 0.5 && hMm <= item.max_mm + 0.5);
                    badge.className = 'font-badge ' + (inRange ? 'ok' : 'warn');
                    badge.textContent = inRange
                        ? ('✓ Ideal (' + item.min_mm + '–' + item.max_mm + ' mm)')
                        : ('Best ' + item.min_mm + '–' + item.max_mm + ' mm');
                }
                var previewBox = card.querySelector('.font-preview-box');
                if (previewBox && fontCache[item.id]) {
                    renderFontPreviewInto(previewBox, fontCache[item.id], text, colorHex, arcR, hMm);
                }
            });
        }

        async function populateFontGallery() {
            if (!fontGalleryEl) return;
            fontGalleryEl.innerHTML = '<div class="font-loading">Loading Ink/Stitch font library...</div>';
            try {
                var list = await loadFontManifest();
                fontGalleryEl.innerHTML = '';
                list.forEach(function(item) {
                    var card = document.createElement('div');
                    card.className = 'font-card';
                    card.dataset.fontId = item.id;

                    var head = document.createElement('div');
                    head.className = 'font-card-head';
                    var nameEl = document.createElement('span');
                    nameEl.className = 'font-card-name';
                    nameEl.textContent = item.name;
                    var badge = document.createElement('span');
                    badge.className = 'font-badge ok';
                    badge.textContent = item.min_mm + '–' + item.max_mm + ' mm';
                    head.appendChild(nameEl);
                    head.appendChild(badge);
                    card.appendChild(head);

                    var prevBox = document.createElement('div');
                    prevBox.className = 'font-preview-box';
                    prevBox.innerHTML = '<span style="color:#64748b;font-size:11.5px;">Loading glyphs...</span>';
                    card.appendChild(prevBox);

                    var foot = document.createElement('div');
                    foot.className = 'font-card-foot';
                    var desc = document.createElement('span');
                    desc.textContent = item.description || (item.keywords || []).join(', ');
                    var btnInsert = document.createElement('button');
                    btnInsert.className = 'btn-accent';
                    btnInsert.textContent = 'Insert';
                    btnInsert.addEventListener('click', async function() {
                        btnInsert.disabled = true;
                        btnInsert.textContent = 'Inserting...';
                        var M = window.Module;
                        var beforeDepth = (M && M._eatstitch_api_undo_depth) ? M._eatstitch_api_undo_depth() : 0;
                        var txt = (fontTextInp ? fontTextInp.value.trim() : '') || 'Hello!';
                        var hMm = fontHeightInp ? (parseFloat(fontHeightInp.value) || 14) : 14;
                        var col = fontColorInp ? fontColorInp.value : '#1e3a8a';
                        var rep = fontReplaceChk ? !!fontReplaceChk.checked : false;
                        var res = await insertInkstitchFontText(item.id, {
                            text: txt,
                            height_mm: hMm,
                            color: col,
                            arc_radius_mm: getCurrentFontArcRadiusMm(),
                            replace_document: rep,
                            id_prefix: 'font_' + item.id
                        });
                        btnInsert.disabled = false;
                        btnInsert.textContent = 'Insert';
                        if (res.ok) {
                            closeFontModal();
                            var warnTxt = res.scale_warning ? ' (outside ideal scale range — check stitch density)' : '';
                            appendNotice('Inserted "' + txt + '" in ' + item.name + ' · ' +
                                (res.stats ? res.stats.stitch_count : 0) + ' stitches' + warnTxt + '.',
                                { revertToDepth: beforeDepth });
                        } else {
                            appendError('Font insert failed: ' + (res.error || 'Unknown error'));
                        }
                    });
                    foot.appendChild(desc);
                    foot.appendChild(btnInsert);
                    card.appendChild(foot);
                    fontGalleryEl.appendChild(card);

                    // Lazy-load each font package and render live preview as soon as it arrives
                    loadFontPackage(item.id).then(function(pkg) {
                        var t = fontTextInp ? fontTextInp.value : 'Hello!';
                        var c = fontColorInp ? fontColorInp.value : '#1e3a8a';
                        var h = fontHeightInp ? (parseFloat(fontHeightInp.value) || 14) : 14;
                        renderFontPreviewInto(prevBox, pkg, t, c, getCurrentFontArcRadiusMm(), h);
                        refreshFontGalleryPreviews();
                    }).catch(function(err) {
                        prevBox.innerHTML = '<span style="color:#ef4444;font-size:11px;">' + (err.message || 'Load failed') + '</span>';
                    });
                });
                refreshFontGalleryPreviews();
            } catch (err) {
                fontGalleryEl.innerHTML = '<div class="font-loading">' + (err.message || 'Failed to load fonts.') + '</div>';
            }
        }

        function openFontModal() {
            if (!fontModal) return;
            fontModal.classList.add('open');
            fontModal.setAttribute('aria-hidden', 'false');
            if (!fontManifest || (fontGalleryEl && !fontGalleryEl.querySelector('.font-card'))) {
                populateFontGallery();
            } else {
                refreshFontGalleryPreviews();
            }
            if (fontTextInp) {
                fontTextInp.focus();
                fontTextInp.select();
            }
        }

        function closeFontModal() {
            if (!fontModal) return;
            fontModal.classList.remove('open');
            fontModal.setAttribute('aria-hidden', 'true');
        }

        if (fontToolBtn) fontToolBtn.addEventListener('click', openFontModal);
        if (fontCloseBtn) fontCloseBtn.addEventListener('click', closeFontModal);
        if (fontModal) {
            fontModal.addEventListener('click', function(e) {
                if (e.target === fontModal) closeFontModal();
            });
        }
        if (fontTextInp) fontTextInp.addEventListener('input', refreshFontGalleryPreviews);
        if (fontHeightInp) fontHeightInp.addEventListener('input', refreshFontGalleryPreviews);
        if (fontColorInp) fontColorInp.addEventListener('input', refreshFontGalleryPreviews);
        if (fontArcSel) fontArcSel.addEventListener('change', refreshFontGalleryPreviews);
        if (fontArcRadiusInp) fontArcRadiusInp.addEventListener('input', refreshFontGalleryPreviews);

        // Custom user Ink/Stitch font-pack upload (select font.json + glyph .svg together)
        if (fontUploadBtn && fontUploadInp) {
            fontUploadBtn.addEventListener('click', function() {
                fontUploadInp.value = '';
                fontUploadInp.click();
            });
            fontUploadInp.addEventListener('change', async function() {
                var files = Array.from(fontUploadInp.files || []);
                if (files.length < 2) {
                    appendNotice('Select both font.json and the glyph .svg file from your Ink/Stitch font folder.');
                    return;
                }
                var jsonFile = files.find(function(f) { return f.name.toLowerCase().endsWith('.json'); });
                var svgFile = files.find(function(f) { return f.name.toLowerCase().endsWith('.svg'); });
                if (!jsonFile || !svgFile) {
                    appendError('Custom font import requires one .json (font.json) and one .svg (e.g. ltr.svg) file.');
                    return;
                }
                try {
                    var rawJson = await jsonFile.text();
                    var rawSvg = await svgFile.text();
                    var meta = JSON.parse(rawJson.replace(/^\uFEFF/, ''));
                    var glyphs = parseFontGlyphsForPreview(rawSvg);
                    if (!Object.keys(glyphs).length) {
                        appendError('No GlyphLayer-* groups found in "' + svgFile.name + '".');
                        return;
                    }
                    await loadFontManifest();
                    var baseName = (meta.name || svgFile.name.replace(/\.svg$/i, '') || 'Custom Font').trim();
                    var customId = 'custom_' + baseName.toLowerCase().replace(/[^a-z0-9]+/g, '_') + '_' + (Date.now() % 10000);
                    var baseSize = meta.size || 15;
                    var entry = {
                        id: customId,
                        name: baseName + ' (Custom)',
                        description: meta.description || ('Imported pack · ' + Object.keys(glyphs).length + ' glyphs'),
                        min_mm: Math.round(baseSize * (meta.min_scale || 0.7)),
                        max_mm: Math.round(baseSize * (meta.max_scale || 2.0)),
                        svg: svgFile.name,
                        custom: true
                    };
                    fontManifest.unshift(entry);
                    fontCache[customId] = {
                        id: customId,
                        entry: entry,
                        meta: meta,
                        rawJson: rawJson,
                        rawSvg: rawSvg,
                        glyphs: glyphs
                    };
                    await populateFontGallery();
                    appendNotice('Imported custom Ink/Stitch font "' + baseName + '" (' + Object.keys(glyphs).length + ' glyphs).');
                } catch (err) {
                    appendError('Custom font import failed: ' + (err && err.message ? err.message : String(err)));
                }
            });
        }

        // ---------------------------------------------------------------------
        // Saved Designs & Auto-Save (IndexedDB — iOS/iPadOS Safari 15.2+ safe)
        // ---------------------------------------------------------------------
        var PROJECTS_DB_NAME = 'eatstitch_studio_v1';
        var PROJECTS_DB_VERSION = 1;
        var projectDbPromise = null;

        var projectsModal = document.getElementById('projects-modal');
        var projectsGalleryEl = document.getElementById('projects-gallery');
        var projectNameInp = document.getElementById('inp-project-name');
        var btnProjects = document.getElementById('btn-projects');
        var btnSaveProject = document.getElementById('btn-save-project');
        var btnProjectsClose = document.getElementById('btn-projects-close');
        var btnModalSave = document.getElementById('btn-modal-save');
        var btnModalSaveCopy = document.getElementById('btn-modal-save-copy');

        function openProjectDB() {
            if (projectDbPromise) return projectDbPromise;
            if (!window.indexedDB) {
                return Promise.reject(new Error('IndexedDB is unavailable in this browser.'));
            }
            projectDbPromise = new Promise(function(resolve, reject) {
                var req = window.indexedDB.open(PROJECTS_DB_NAME, PROJECTS_DB_VERSION);
                req.onupgradeneeded = function(e) {
                    var db = e.target.result;
                    if (!db.objectStoreNames.contains('projects')) {
                        db.createObjectStore('projects', { keyPath: 'id' });
                    }
                    if (!db.objectStoreNames.contains('meta')) {
                        db.createObjectStore('meta', { keyPath: 'key' });
                    }
                };
                req.onsuccess = function(e) { resolve(e.target.result); };
                req.onerror = function(e) {
                    projectDbPromise = null;
                    reject(e.target.error || new Error('Failed to open local design storage.'));
                };
            });
            return projectDbPromise;
        }

        function idbGet(storeName, key) {
            return openProjectDB().then(function(db) {
                return new Promise(function(resolve, reject) {
                    var tx = db.transaction(storeName, 'readonly');
                    var req = tx.objectStore(storeName).get(key);
                    req.onsuccess = function() { resolve(req.result || null); };
                    req.onerror = function() { reject(req.error); };
                });
            });
        }

        function idbPut(storeName, value) {
            return openProjectDB().then(function(db) {
                return new Promise(function(resolve, reject) {
                    var tx = db.transaction(storeName, 'readwrite');
                    tx.objectStore(storeName).put(value);
                    tx.oncomplete = function() { resolve(true); };
                    tx.onerror = function() { reject(tx.error); };
                });
            });
        }

        function idbDelete(storeName, key) {
            return openProjectDB().then(function(db) {
                return new Promise(function(resolve, reject) {
                    var tx = db.transaction(storeName, 'readwrite');
                    tx.objectStore(storeName).delete(key);
                    tx.oncomplete = function() { resolve(true); };
                    tx.onerror = function() { reject(tx.error); };
                });
            });
        }

        function idbGetAll(storeName) {
            return openProjectDB().then(function(db) {
                return new Promise(function(resolve, reject) {
                    var tx = db.transaction(storeName, 'readonly');
                    var req = tx.objectStore(storeName).getAll();
                    req.onsuccess = function() { resolve(req.result || []); };
                    req.onerror = function() { reject(req.error); };
                });
            });
        }

        function captureProjectThumbnail() {
            try {
                if (!canvas || canvas.width <= 0 || canvas.height <= 0) return '';
                var maxW = 320, maxH = 200;
                var scale = Math.min(maxW / canvas.width, maxH / canvas.height, 1);
                var w = Math.max(1, Math.round(canvas.width * scale));
                var h = Math.max(1, Math.round(canvas.height * scale));
                var out = document.createElement('canvas');
                out.width = w;
                out.height = h;
                var ctx = out.getContext('2d');
                ctx.fillStyle = '#0f172a';
                ctx.fillRect(0, 0, w, h);
                ctx.drawImage(canvas, 0, 0, canvas.width, canvas.height, 0, 0, w, h);
                return out.toDataURL('image/jpeg', 0.72);
            } catch (_) {
                return '';
            }
        }

        function captureCurrentDesignPayload(includeThumb) {
            var M = window.Module;
            if (!M) return null;
            var hasSvg = M._eatstitch_has_svg ? M._eatstitch_has_svg() : 0;
            var format = hasSvg ? 'svg' : 'pes';
            var sz = 0;
            var ptr = 0;
            if (hasSvg && M._eatstitch_export_svg_size && M._eatstitch_export_svg_data) {
                sz = M._eatstitch_export_svg_size();
                ptr = M._eatstitch_export_svg_data();
            } else if (M._eatstitch_export_pes_size && M._eatstitch_export_pes_data) {
                format = 'pes';
                sz = M._eatstitch_export_pes_size();
                ptr = M._eatstitch_export_pes_data();
            }
            if (!ptr || sz <= 0) return null;
            var dataCopy = new Uint8Array(M.HEAPU8.subarray(ptr, ptr + sz));
            return {
                format: format,
                data: dataCopy,
                hoop: M._eatstitch_get_hoop_preset ? M._eatstitch_get_hoop_preset() : 0,
                stitches: M._eatstitch_get_stitch_count ? M._eatstitch_get_stitch_count() : 0,
                colors: M._eatstitch_get_color_count ? M._eatstitch_get_color_count() : 0,
                widthMm: M._eatstitch_get_width_mm ? Number(M._eatstitch_get_width_mm().toFixed(1)) : 0,
                heightMm: M._eatstitch_get_height_mm ? Number(M._eatstitch_get_height_mm().toFixed(1)) : 0,
                thumbnail: includeThumb ? captureProjectThumbnail() : '',
                updatedAt: Date.now()
            };
        }

        function writeAutoSave() {
            var payload = captureCurrentDesignPayload(false);
            if (!payload) return Promise.resolve();
            return idbPut('meta', {
                key: 'autosave',
                projectId: currentProjectId,
                name: currentProjectName,
                format: payload.format,
                data: payload.data,
                hoop: payload.hoop,
                updatedAt: payload.updatedAt
            }).catch(function() {});
        }

        function scheduleAutoSave() {
            if (autoSaveTimer) clearTimeout(autoSaveTimer);
            autoSaveTimer = setTimeout(function() {
                autoSaveTimer = null;
                writeAutoSave();
            }, 1200);
        }

        function restoreAutoSavedSession() {
            idbGet('meta', 'autosave').then(function(rec) {
                if (!rec || !rec.data || !rec.data.byteLength) return;
                var bytes = rec.data instanceof Uint8Array ? rec.data : new Uint8Array(rec.data);
                if (bytes.length === 0) return;
                suppressAutoSave = true;
                try {
                    var ok = loadEmbroideryBytes(bytes, rec.format || 'svg');
                    if (ok) {
                        var M = window.Module;
                        if (typeof rec.hoop === 'number' && M && M._eatstitch_set_hoop_preset) {
                            M._eatstitch_set_hoop_preset(rec.hoop);
                        }
                        currentProjectId = rec.projectId || null;
                        currentProjectName = rec.name || 'Untitled Design';
                        if (projectNameInp) projectNameInp.value = currentProjectName;
                        document.getElementById('sim-slider').value = 1000;
                        document.getElementById('sim-pct').textContent = '100%';
                        refreshStats();
                        appendNotice('Restored last session: "' + currentProjectName + '".');
                    }
                } finally {
                    suppressAutoSave = false;
                }
            }).catch(function() {});
        }

        function formatRelativeTime(ts) {
            if (!ts) return '';
            var diff = Math.max(0, Date.now() - ts);
            var sec = Math.floor(diff / 1000);
            if (sec < 45) return 'Just now';
            var min = Math.floor(sec / 60);
            if (min < 60) return min + 'm ago';
            var hr = Math.floor(min / 60);
            if (hr < 24) return hr + 'h ago';
            var days = Math.floor(hr / 24);
            if (days < 7) return days + 'd ago';
            try { return new Date(ts).toLocaleDateString(); } catch (_) { return ''; }
        }

        function flashSaveButton() {
            if (!btnSaveProject) return;
            var orig = btnSaveProject.textContent;
            btnSaveProject.textContent = 'Saved ✓';
            btnSaveProject.classList.add('active');
            setTimeout(function() {
                btnSaveProject.textContent = orig;
                btnSaveProject.classList.remove('active');
            }, 1400);
        }

        function saveCurrentProject(asCopy, explicitName) {
            var payload = captureCurrentDesignPayload(true);
            if (!payload) {
                appendError('Nothing to save yet.');
                return Promise.resolve(false);
            }
            var chosenName = (typeof explicitName === 'string' ? explicitName : currentProjectName).trim() || 'Untitled Design';
            var id = (!asCopy && currentProjectId)
                ? currentProjectId
                : ('proj_' + Date.now() + '_' + Math.random().toString(36).slice(2, 7));

            var record = {
                id: id,
                name: chosenName,
                format: payload.format,
                data: payload.data,
                hoop: payload.hoop,
                stitches: payload.stitches,
                colors: payload.colors,
                widthMm: payload.widthMm,
                heightMm: payload.heightMm,
                thumbnail: payload.thumbnail,
                updatedAt: payload.updatedAt
            };

            return idbPut('projects', record).then(function() {
                currentProjectId = id;
                currentProjectName = chosenName;
                if (projectNameInp) projectNameInp.value = chosenName;
                flashSaveButton();
                writeAutoSave();
                appendNotice('Saved "' + chosenName + '" to browser library.');
                if (projectsModal && projectsModal.classList.contains('open')) {
                    renderProjectsGallery();
                }
                return true;
            }).catch(function(err) {
                appendError('Save failed: ' + (err && err.message ? err.message : String(err)));
                return false;
            });
        }

        function quickSaveCurrentProject() {
            return saveCurrentProject(false, currentProjectName);
        }

        function openSavedProject(rec) {
            if (!rec || !rec.data) return;
            var bytes = rec.data instanceof Uint8Array ? rec.data : new Uint8Array(rec.data);
            suppressAutoSave = true;
            var ok = false;
            try {
                ok = loadEmbroideryBytes(bytes, rec.format || 'svg');
                if (ok) {
                    var M = window.Module;
                    if (typeof rec.hoop === 'number' && M && M._eatstitch_set_hoop_preset) {
                        M._eatstitch_set_hoop_preset(rec.hoop);
                    }
                    if (M && M._eatstitch_reset_camera) M._eatstitch_reset_camera();
                    currentProjectId = rec.id;
                    currentProjectName = rec.name || 'Untitled Design';
                    if (projectNameInp) projectNameInp.value = currentProjectName;
                    pendingContexts = pendingContexts.filter(function(c) { return c.kind === 'image'; });
                    renderContextStrip();
                    document.getElementById('sim-slider').value = 1000;
                    document.getElementById('sim-pct').textContent = '100%';
                    refreshStats();
                }
            } finally {
                suppressAutoSave = false;
            }
            if (ok) {
                writeAutoSave();
                closeProjectsModal();
                appendNotice('Opened saved design "' + currentProjectName + '".');
            } else {
                appendError('Could not load saved design "' + (rec.name || 'Untitled') + '".');
            }
        }

        function renderProjectsGallery() {
            if (!projectsGalleryEl) return;
            projectsGalleryEl.innerHTML = '<div class="font-loading">Loading saved designs...</div>';
            idbGetAll('projects').then(function(list) {
                list.sort(function(a, b) { return (b.updatedAt || 0) - (a.updatedAt || 0); });
                projectsGalleryEl.innerHTML = '';
                if (list.length === 0) {
                    projectsGalleryEl.innerHTML =
                        '<div class="font-loading">No saved designs yet. Click <strong>Save Current</strong> above to store this design in your browser library.</div>';
                    return;
                }
                list.forEach(function(rec) {
                    var isActive = rec.id === currentProjectId;
                    var card = document.createElement('div');
                    card.className = 'project-card' + (isActive ? ' active' : '');

                    var thumb = document.createElement('div');
                    thumb.className = 'project-thumb';
                    if (rec.thumbnail) {
                        var img = document.createElement('img');
                        img.src = rec.thumbnail;
                        img.alt = rec.name || 'Design preview';
                        thumb.appendChild(img);
                    } else {
                        thumb.innerHTML = '<span class="project-thumb-empty">✦</span>';
                    }
                    thumb.addEventListener('click', function() { openSavedProject(rec); });
                    card.appendChild(thumb);

                    var head = document.createElement('div');
                    head.className = 'font-card-head';
                    var title = document.createElement('span');
                    title.className = 'font-card-name';
                    title.textContent = rec.name || 'Untitled Design';
                    var badges = document.createElement('span');
                    badges.className = 'project-badges';
                    badges.innerHTML =
                        (isActive ? '<span class="font-badge ok">Active</span>' : '') +
                        '<span class="project-fmt-badge">' + escapeHtml((rec.format || 'svg').toUpperCase()) + '</span>';
                    head.appendChild(title);
                    head.appendChild(badges);
                    card.appendChild(head);

                    var meta = document.createElement('div');
                    meta.className = 'project-meta';
                    meta.textContent =
                        (rec.stitches || 0).toLocaleString() + ' stitches · ' +
                        (rec.colors || 0) + ' colors · ' +
                        (rec.widthMm || 0) + '×' + (rec.heightMm || 0) + ' mm · ' +
                        formatRelativeTime(rec.updatedAt);
                    card.appendChild(meta);

                    var foot = document.createElement('div');
                    foot.className = 'project-actions';

                    var btnOpen = document.createElement('button');
                    btnOpen.className = 'btn-accent';
                    btnOpen.textContent = 'Open';
                    btnOpen.addEventListener('click', function() { openSavedProject(rec); });

                    var btnRename = document.createElement('button');
                    btnRename.className = 'btn-ghost';
                    btnRename.textContent = 'Rename';
                    btnRename.addEventListener('click', function() {
                        var next = window.prompt('Rename design:', rec.name || 'Untitled Design');
                        if (!next || !next.trim()) return;
                        rec.name = next.trim();
                        rec.updatedAt = Date.now();
                        idbPut('projects', rec).then(function() {
                            if (currentProjectId === rec.id) {
                                currentProjectName = rec.name;
                                if (projectNameInp) projectNameInp.value = currentProjectName;
                                writeAutoSave();
                            }
                            renderProjectsGallery();
                        });
                    });

                    var btnDelete = document.createElement('button');
                    btnDelete.className = 'btn-ghost project-del-btn';
                    btnDelete.textContent = 'Delete';
                    btnDelete.addEventListener('click', function() {
                        if (!window.confirm('Delete "' + (rec.name || 'Untitled Design') + '" from this browser?')) return;
                        idbDelete('projects', rec.id).then(function() {
                            if (currentProjectId === rec.id) currentProjectId = null;
                            renderProjectsGallery();
                        });
                    });

                    foot.appendChild(btnOpen);
                    foot.appendChild(btnRename);
                    foot.appendChild(btnDelete);
                    card.appendChild(foot);
                    projectsGalleryEl.appendChild(card);
                });
            }).catch(function(err) {
                projectsGalleryEl.innerHTML = '<div class="font-loading">' + escapeHtml(err && err.message ? err.message : 'Unable to access browser storage.') + '</div>';
            });
        }

        function openProjectsModal() {
            if (!projectsModal) return;
            if (projectNameInp) projectNameInp.value = currentProjectName || 'Untitled Design';
            projectsModal.classList.add('open');
            projectsModal.setAttribute('aria-hidden', 'false');
            renderProjectsGallery();
        }

        function closeProjectsModal() {
            if (!projectsModal) return;
            projectsModal.classList.remove('open');
            projectsModal.setAttribute('aria-hidden', 'true');
        }

        if (btnProjects) btnProjects.addEventListener('click', openProjectsModal);
        if (btnSaveProject) btnSaveProject.addEventListener('click', quickSaveCurrentProject);
        if (btnProjectsClose) btnProjectsClose.addEventListener('click', closeProjectsModal);
        if (projectsModal) {
            projectsModal.addEventListener('click', function(e) {
                if (e.target === projectsModal) closeProjectsModal();
            });
        }
        if (btnModalSave) {
            btnModalSave.addEventListener('click', function() {
                var nm = projectNameInp ? projectNameInp.value : currentProjectName;
                saveCurrentProject(false, nm);
            });
        }
        if (btnModalSaveCopy) {
            btnModalSaveCopy.addEventListener('click', function() {
                var nm = projectNameInp ? projectNameInp.value : currentProjectName;
                saveCurrentProject(true, nm);
            });
        }

        // Start with chat sidebar open on wide screens, collapsed on small phones
        setChatOpen(window.innerWidth > 780);
    }

    if (document.readyState === 'loading') {
        document.addEventListener('DOMContentLoaded', initEatstitchUI);
    } else {
        initEatstitchUI();
    }
})();
