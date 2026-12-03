# Eatstitch Guidelines & AI Agent Rules

## CRITICAL POLICY: NO AUTOMATED TESTS OR BACKGROUND GPU/AUDIO PROCESSES

### 1. Absolute Prohibition of Automated Testing
- **Under NO circumstances should automated tests be run.**
- The user actively tests updates manually. Test execution is strictly reserved for the user unless explicitly and manually requested (e.g., "run tests now").
- Strictly prohibited from running automatically:
  - Unit test binaries (`*test*.exe`, `*diag*.exe`).
  - Test suites and test runners (`ctest`, `ninja test`).
  - Build script test flags (`.\build.ps1 -Test`).
  - Smoke tests or headless verification flags (`--smoke-test`, `--headless`).
  - Ad-hoc diagnostic or verification binaries.
- Do NOT run tests under the guise of "debugging", "diagnostics", or "verifying changes".

### 2. Windows System Stability and Background Process Safety
- Executables in this repository initialize hardware graphics contexts (WebGPU / `wgpu-native`, DirectX, Vulkan, OpenGL). Running them in subshells or pushing them to background tasks hangs the process, leaks GPU contexts, and stalls Windows and Antigravity IDE.
- If the user explicitly requests compiling or building, ALWAYS specify flags that inhibit running or launching:
  - When running `build.ps1`: pass `-NoRun -NoLaunch`.
  - When running `cmake --build`: only target specified non-test targets, and never execute the resulting binary.

---

## Architecture Guardrails
- **Keep binaries lean:** Do not add heavy dependencies (no `librsvg`, `GEOS`, `Boost`, `Python`, or `Electron`). Use `pugixml` + `Clipper2` + C++20 STL.
- **Preserve Ink/Stitch compatibility:** Never strip `inkstitch:*` or `inkscape:*` XML attributes when loading or saving `.svg` files.
- **iPad Safari 15.2+ WebGL2 compatibility:** Keep the standalone WebGL2 build single-threaded with zero `SharedArrayBuffer` / COOP-COEP requirements.
