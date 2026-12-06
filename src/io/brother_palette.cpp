#include "eatstitch/io/brother_palette.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>

namespace eatstitch {

namespace {

// Standard Brother 64-color PEC thread table (indices 1..64, matching pyembroidery / Ink/Stitch).
constexpr BrotherThreadEntry kBrotherPalette[64] = {
    { 1, { 26,  10, 148}, "Prussian Blue",    "406"},
    { 2, { 15, 117, 255}, "Blue",             "405"},
    { 3, {  0, 147,  76}, "Teal Green",       "534"},
    { 4, {186, 189, 246}, "Corn Flower Blue", "415"},
    { 5, {236,   0,   0}, "Red",              "800"},
    { 6, {228, 153,  90}, "Reddish Brown",    "339"},
    { 7, {204,  72, 171}, "Magenta",          "620"},
    { 8, {253, 196, 250}, "Light Lilac",      "607"},
    { 9, {221, 132, 205}, "Lilac",            "612"},
    {10, {107, 194, 138}, "Mint Green",       "509"},
    {11, {228, 169,  69}, "Deep Gold",        "214"},
    {12, {255,  66,  22}, "Orange",           "208"},
    {13, {255, 240, 109}, "Yellow",           "205"},
    {14, {172, 224,  71}, "Lime Green",       "513"},
    {15, { 78,  41, 144}, "Brass",            "328"},
    {16, {199, 192, 185}, "Silver",           "704"},
    {17, { 34, 139,  34}, "Russet Brown",     "337"},
    {18, {240, 240, 240}, "Cream Brown",      "399"},
    {19, {136, 136, 136}, "Pewter",           "707"},
    {20, {  0,   0,   0}, "Black",            "900"},
    {21, { 11,  47, 132}, "Ultramarine",      "406"},
    {22, {108,  39, 128}, "Royal Purple",     "613"},
    {23, { 84,  84,  84}, "Dark Gray",        "707"},
    {24, { 63,  53,  34}, "Dark Brown",       "323"},
    {25, {220,  28,  72}, "Deep Rose",        "086"},
    {26, {164, 132,  92}, "Light Brown",      "323"},
    {27, {255, 160, 140}, "Salmon Pink",      "079"},
    {28, {255,  77, 136}, "Vermilion",        "030"},
    {29, {255, 255, 255}, "White",            "001"},
    {30, {106,  28, 138}, "Violet",           "614"},
    {31, {178, 118,  36}, "Seacrest",         "542"},
    {32, { 72, 178, 226}, "Sky Blue",         "420"},
    {33, {242, 188,  44}, "Pumpkin",          "209"},
    {34, {244, 242, 196}, "Cream Yellow",     "202"},
    {35, {196, 148,  66}, "Khaki",            "348"},
    {36, {168,  92,  44}, "Clay Brown",       "333"},
    {37, { 36, 124,  68}, "Leaf Green",       "515"},
    {38, {  0, 128, 128}, "Peacock Blue",     "419"},
    {39, { 90, 110, 130}, "Gray",             "707"},
    {40, {212, 178, 140}, "Warm Gray",        "307"},
    {41, { 60,  90,  40}, "Dark Olive",       "517"},
    {42, {255, 214, 170}, "Flesh Pink",       "058"},
    {43, {255, 174, 200}, "Pink",             "085"},
    {44, { 26, 154,  88}, "Deep Green",       "507"},
    {45, {188, 146, 216}, "Lavender",         "810"},
    {46, {174, 152, 186}, "Wisteria Violet",  "607"},
    {47, {226, 212, 174}, "Beige",            "399"},
    {48, {194,  24,  68}, "Carmine",          "807"},
    {49, {214,  88,  44}, "Amber Red",        "339"},
    {50, {126, 138,  40}, "Olive Green",      "519"},
    {51, {210,  72, 148}, "Dark Fuchsia",     "126"},
    {52, {248, 146,  44}, "Tangerine",        "208"},
    {53, {134, 194, 224}, "Light Blue",       "019"},
    {54, { 18, 166,  92}, "Emerald Green",    "509"},
    {55, {118,  44, 142}, "Purple",           "613"},
    {56, { 92, 136,  52}, "Moss Green",       "517"},
    {57, {255, 198, 144}, "Flesh Pink 2",     "058"},
    {58, {236, 186,  48}, "Harvest Gold",     "214"},
    {59, { 32,  92, 176}, "Electric Blue",    "405"},
    {60, {255, 166, 202}, "Lemon Yellow",     "205"},
    {61, {114, 188,  72}, "Fresh Green",      "513"},
    {62, {246, 144,  30}, "Applique Material","000"},
    {63, {255, 120, 120}, "Applique Position","000"},
    {64, {220, 220, 220}, "Applique",         "000"},
};

// Madeira Polyneon 40 wt core embroidery thread chart
constexpr ThreadColorEntry kMadeiraPolyneon[] = {
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1800", "Black",              {  0,   0,   0}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1801", "Super White",        {255, 255, 255}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1802", "Natural White",      {246, 244, 236}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1803", "Cream",              {244, 232, 198}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1810", "Light Gray",         {198, 200, 204}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1811", "Silver Gray",        {158, 162, 168}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1840", "Charcoal",           { 84,  88,  94}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1841", "Dark Pewter",        { 56,  58,  64}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1839", "Fire Engine Red",    {220,  22,  32}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1838", "Crimson Red",        {182,  16,  34}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1837", "Burgundy",           {122,  18,  40}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1981", "Scarlet",            {238,  44,  38}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1965", "Tangerine",          {248, 114,  26}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1678", "Bright Orange",      {252,  92,  24}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1972", "Sunflower Yellow",   {252, 206,  32}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1924", "Lemon Yellow",       {254, 238,  94}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1670", "Gold",               {226, 174,  48}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1825", "Old Gold",           {186, 142,  46}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1988", "Kelly Green",        {  0, 152,  68}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1951", "Emerald Green",      {  0, 128,  72}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1970", "Forest Green",       { 24,  86,  48}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1848", "Lime Green",         {148, 212,  52}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1902", "Mint Green",         {122, 206, 158}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1894", "Olive Green",        {108, 124,  48}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1891", "Teal",               {  0, 134, 138}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1895", "Turquoise",          { 22, 184, 206}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1875", "Sky Blue",           {106, 188, 236}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1876", "Cornflower Blue",    { 76, 134, 218}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1934", "Royal Blue",         { 20,  68, 178}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1842", "Cobalt Blue",        { 26,  52, 148}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1843", "Navy Blue",          { 18,  30,  88}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1832", "Purple",             {108,  40, 146}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1833", "Deep Violet",        { 72,  26, 114}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1831", "Lavender",           {176, 144, 212}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1820", "Baby Pink",          {252, 192, 212}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1921", "Bubblegum Pink",     {246, 126, 172}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1823", "Hot Pink",           {232,  42, 134}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1922", "Magenta",            {194,  34, 128}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1815", "Peach",              {252, 198, 162}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1818", "Coral",              {244, 122, 104}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1855", "Tan",                {208, 174, 130}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1857", "Caramel Brown",      {168, 108,  58}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1858", "Chestnut Brown",     {124,  68,  38}},
    {ThreadBrand::MadeiraPolyneon, "Madeira Polyneon", "1859", "Dark Chocolate",     { 68,  42,  28}},
};

// Madeira Classic Rayon 40 wt core embroidery thread chart
constexpr ThreadColorEntry kMadeiraRayon[] = {
    {ThreadBrand::MadeiraRayon, "Madeira Rayon", "1000", "Black",            {  0,   0,   0}},
    {ThreadBrand::MadeiraRayon, "Madeira Rayon", "1001", "White",            {255, 255, 255}},
    {ThreadBrand::MadeiraRayon, "Madeira Rayon", "1002", "Soft White",       {248, 244, 234}},
    {ThreadBrand::MadeiraRayon, "Madeira Rayon", "1082", "Ecru",             {236, 224, 196}},
    {ThreadBrand::MadeiraRayon, "Madeira Rayon", "1011", "Silver Gray",      {186, 190, 194}},
    {ThreadBrand::MadeiraRayon, "Madeira Rayon", "1041", "Dark Gray",        { 92,  96, 102}},
    {ThreadBrand::MadeiraRayon, "Madeira Rayon", "1147", "Christmas Red",    {216,  20,  32}},
    {ThreadBrand::MadeiraRayon, "Madeira Rayon", "1037", "Red",              {234,  34,  42}},
    {ThreadBrand::MadeiraRayon, "Madeira Rayon", "1181", "Garnet",           {146,  18,  38}},
    {ThreadBrand::MadeiraRayon, "Madeira Rayon", "1078", "Orange",           {248, 104,  24}},
    {ThreadBrand::MadeiraRayon, "Madeira Rayon", "1065", "Rust Orange",      {212,  82,  34}},
    {ThreadBrand::MadeiraRayon, "Madeira Rayon", "1024", "Yellow",           {252, 224,  46}},
    {ThreadBrand::MadeiraRayon, "Madeira Rayon", "1023", "Canary Yellow",    {254, 238,  98}},
    {ThreadBrand::MadeiraRayon, "Madeira Rayon", "1070", "Gold",             {228, 178,  44}},
    {ThreadBrand::MadeiraRayon, "Madeira Rayon", "1025", "Antique Gold",     {192, 146,  48}},
    {ThreadBrand::MadeiraRayon, "Madeira Rayon", "1251", "Emerald",          {  0, 142,  74}},
    {ThreadBrand::MadeiraRayon, "Madeira Rayon", "1051", "Kelly Green",      { 18, 162,  76}},
    {ThreadBrand::MadeiraRayon, "Madeira Rayon", "1170", "Pine Green",       { 28,  94,  54}},
    {ThreadBrand::MadeiraRayon, "Madeira Rayon", "1049", "Lime",             {154, 214,  62}},
    {ThreadBrand::MadeiraRayon, "Madeira Rayon", "1091", "Teal",             {  0, 128, 136}},
    {ThreadBrand::MadeiraRayon, "Madeira Rayon", "1095", "Aqua",             { 42, 192, 214}},
    {ThreadBrand::MadeiraRayon, "Madeira Rayon", "1075", "Sky Blue",         {112, 192, 238}},
    {ThreadBrand::MadeiraRayon, "Madeira Rayon", "1076", "Royal Blue",       { 24,  76, 184}},
    {ThreadBrand::MadeiraRayon, "Madeira Rayon", "1042", "Navy",             { 20,  34,  96}},
    {ThreadBrand::MadeiraRayon, "Madeira Rayon", "1032", "Purple",           {114,  42, 152}},
    {ThreadBrand::MadeiraRayon, "Madeira Rayon", "1031", "Lilac",            {184, 146, 216}},
    {ThreadBrand::MadeiraRayon, "Madeira Rayon", "1120", "Light Pink",       {252, 186, 208}},
    {ThreadBrand::MadeiraRayon, "Madeira Rayon", "1109", "Hot Pink",         {232,  48, 136}},
    {ThreadBrand::MadeiraRayon, "Madeira Rayon", "1015", "Peach",            {252, 202, 166}},
    {ThreadBrand::MadeiraRayon, "Madeira Rayon", "1055", "Beige",            {212, 180, 138}},
    {ThreadBrand::MadeiraRayon, "Madeira Rayon", "1057", "Medium Brown",     {154,  96,  52}},
    {ThreadBrand::MadeiraRayon, "Madeira Rayon", "1059", "Dark Brown",       { 74,  46,  30}},
};

// DMC Cotton Embroidery Floss core color chart
constexpr ThreadColorEntry kDmcPalette[] = {
    {ThreadBrand::DMC, "DMC", "310",   "Black",                  {  0,   0,   0}},
    {ThreadBrand::DMC, "DMC", "B5200", "Snow White",             {255, 255, 255}},
    {ThreadBrand::DMC, "DMC", "BLANC", "White",                  {252, 252, 250}},
    {ThreadBrand::DMC, "DMC", "ECRU",  "Ecru",                   {240, 234, 218}},
    {ThreadBrand::DMC, "DMC", "762",   "Very Light Pearl Gray",  {236, 236, 236}},
    {ThreadBrand::DMC, "DMC", "415",   "Pearl Gray",             {211, 211, 214}},
    {ThreadBrand::DMC, "DMC", "318",   "Light Steel Gray",       {171, 171, 171}},
    {ThreadBrand::DMC, "DMC", "414",   "Dark Steel Gray",        {140, 140, 140}},
    {ThreadBrand::DMC, "DMC", "317",   "Pewter Gray",            {108, 108, 108}},
    {ThreadBrand::DMC, "DMC", "3799",  "Very Dark Pewter Gray",  { 66,  66,  66}},
    {ThreadBrand::DMC, "DMC", "666",   "Bright Red",             {227,  29,  66}},
    {ThreadBrand::DMC, "DMC", "321",   "Red",                    {199,  43,  59}},
    {ThreadBrand::DMC, "DMC", "817",   "Very Dark Coral Red",    {187,   5,  31}},
    {ThreadBrand::DMC, "DMC", "815",   "Medium Garnet",          {135,   7,  31}},
    {ThreadBrand::DMC, "DMC", "902",   "Very Dark Garnet",       {130,  38,  55}},
    {ThreadBrand::DMC, "DMC", "606",   "Bright Orange-Red",      {250,  50,   3}},
    {ThreadBrand::DMC, "DMC", "740",   "Tangerine",              {255, 139,   0}},
    {ThreadBrand::DMC, "DMC", "970",   "Light Pumpkin",          {247, 139,  19}},
    {ThreadBrand::DMC, "DMC", "741",   "Medium Tangerine",       {255, 163,  43}},
    {ThreadBrand::DMC, "DMC", "742",   "Light Tangerine",        {255, 191,  87}},
    {ThreadBrand::DMC, "DMC", "973",   "Bright Canary",          {255, 227,   0}},
    {ThreadBrand::DMC, "DMC", "444",   "Dark Lemon",             {255, 214,   0}},
    {ThreadBrand::DMC, "DMC", "307",   "Lemon",                  {253, 237,  84}},
    {ThreadBrand::DMC, "DMC", "725",   "Medium Light Topaz",     {255, 200,  64}},
    {ThreadBrand::DMC, "DMC", "783",   "Medium Topaz",           {206, 145,  36}},
    {ThreadBrand::DMC, "DMC", "700",   "Bright Green",           {  7, 115,  27}},
    {ThreadBrand::DMC, "DMC", "702",   "Kelly Green",            { 71, 167,  47}},
    {ThreadBrand::DMC, "DMC", "704",   "Bright Chartreuse",      {158, 207,  52}},
    {ThreadBrand::DMC, "DMC", "699",   "Green",                  {  5, 101,  23}},
    {ThreadBrand::DMC, "DMC", "890",   "Ultra Dark Pistachio",   { 23,  73,  35}},
    {ThreadBrand::DMC, "DMC", "954",   "Nile Green",             {136, 213, 124}},
    {ThreadBrand::DMC, "DMC", "580",   "Dark Moss Green",        {136, 141,  51}},
    {ThreadBrand::DMC, "DMC", "3848",  "Medium Teal Green",      { 85, 147, 146}},
    {ThreadBrand::DMC, "DMC", "3844",  "Dark Bright Turquoise",  { 18, 174, 186}},
    {ThreadBrand::DMC, "DMC", "996",   "Medium Electric Blue",   { 48, 194, 236}},
    {ThreadBrand::DMC, "DMC", "995",   "Dark Electric Blue",     { 38, 150, 182}},
    {ThreadBrand::DMC, "DMC", "798",   "Dark Delft Blue",        { 70, 106, 142}},
    {ThreadBrand::DMC, "DMC", "796",   "Dark Royal Blue",        { 17,  65, 109}},
    {ThreadBrand::DMC, "DMC", "820",   "Very Dark Royal Blue",   { 14,  54,  92}},
    {ThreadBrand::DMC, "DMC", "939",   "Very Dark Navy Blue",    { 27,  40,  83}},
    {ThreadBrand::DMC, "DMC", "3755",  "Baby Blue",              {146, 180, 206}},
    {ThreadBrand::DMC, "DMC", "550",   "Very Dark Violet",       { 92,  24,  78}},
    {ThreadBrand::DMC, "DMC", "552",   "Medium Violet",          {128,  58, 107}},
    {ThreadBrand::DMC, "DMC", "209",   "Dark Lavender",          {163, 123, 167}},
    {ThreadBrand::DMC, "DMC", "210",   "Medium Lavender",        {195, 159, 195}},
    {ThreadBrand::DMC, "DMC", "818",   "Baby Pink",              {255, 223, 217}},
    {ThreadBrand::DMC, "DMC", "604",   "Light Cranberry",        {240, 170, 186}},
    {ThreadBrand::DMC, "DMC", "602",   "Medium Cranberry",       {226,  72, 116}},
    {ThreadBrand::DMC, "DMC", "917",   "Medium Plum",            {155,  19,  89}},
    {ThreadBrand::DMC, "DMC", "948",   "Very Light Peach",       {254, 231, 218}},
    {ThreadBrand::DMC, "DMC", "351",   "Coral",                  {233, 106, 103}},
    {ThreadBrand::DMC, "DMC", "738",   "Very Light Tan",         {236, 204, 158}},
    {ThreadBrand::DMC, "DMC", "434",   "Light Brown",            {152,  94,  51}},
    {ThreadBrand::DMC, "DMC", "801",   "Dark Coffee Brown",      {101,  57,  25}},
    {ThreadBrand::DMC, "DMC", "3371",  "Black Brown",            { 30,  17,   8}},
};

struct LabColor {
    float L;
    float a;
    float b;
};

float srgb_to_linear(uint8_t c) {
    float v = static_cast<float>(c) / 255.0f;
    return (v <= 0.04045f) ? (v / 12.92f) : std::pow((v + 0.055f) / 1.055f, 2.4f);
}

float lab_f(float t) {
    return (t > 0.008856f) ? std::cbrt(t) : (7.787f * t + 16.0f / 116.0f);
}

LabColor rgb_to_lab(ColorRGB rgb) {
    float r = srgb_to_linear(rgb.r);
    float g = srgb_to_linear(rgb.g);
    float b = srgb_to_linear(rgb.b);

    // D65 illuminant
    float x = (r * 0.4124564f + g * 0.3575761f + b * 0.1804375f) / 0.95047f;
    float y = (r * 0.2126729f + g * 0.7151522f + b * 0.0721750f) / 1.00000f;
    float z = (r * 0.0193339f + g * 0.1191920f + b * 0.9503041f) / 1.08883f;

    float fx = lab_f(x);
    float fy = lab_f(y);
    float fz = lab_f(z);

    return {116.0f * fy - 16.0f, 500.0f * (fx - fy), 200.0f * (fy - fz)};
}

} // namespace

ColorRGB brother_palette_color(uint8_t pec_index) {
    if (pec_index == 0) return kBrotherPalette[19].rgb; // Black fallback
    return kBrotherPalette[(pec_index - 1) % 64].rgb;
}

const char* brother_palette_name(uint8_t pec_index) {
    if (pec_index == 0) return kBrotherPalette[19].name;
    return kBrotherPalette[(pec_index - 1) % 64].name;
}

uint8_t nearest_brother_palette_index(ColorRGB rgb) {
    LabColor target = rgb_to_lab(rgb);
    float best_dist_sq = std::numeric_limits<float>::max();
    uint8_t best_idx = 20; // Black fallback

    // Restrict matching to actual thread colors (1..61; 62..64 are applique markers)
    for (int i = 0; i < 61; ++i) {
        LabColor cand = rgb_to_lab(kBrotherPalette[i].rgb);
        float dL = target.L - cand.L;
        float da = target.a - cand.a;
        float db = target.b - cand.b;
        float dist_sq = dL * dL + da * da + db * db;
        if (dist_sq < best_dist_sq) {
            best_dist_sq = dist_sq;
            best_idx = kBrotherPalette[i].index;
        }
    }
    return best_idx;
}

bool find_brother_thread(const std::string& query, BrotherThreadEntry& out_entry) {
    auto norm = [](std::string s) {
        std::string r;
        for (unsigned char c : s) {
            if (std::isalnum(c)) r.push_back(static_cast<char>(std::tolower(c)));
        }
        return r;
    };

    std::string q = norm(query);
    if (q.empty()) return false;
    // Strip optional "brother" prefix
    if (q.rfind("brother", 0) == 0 && q.size() > 7) {
        q = q.substr(7);
    }

    // 1. Exact match on name or catalog code
    for (int i = 0; i < 61; ++i) {
        std::string n = norm(kBrotherPalette[i].name);
        std::string code = norm(kBrotherPalette[i].catalog_code);
        if (q == n || q == code || q == (code + n) || q == (n + code)) {
            out_entry = kBrotherPalette[i];
            return true;
        }
    }
    // 2. Substring match on name or catalog code
    for (int i = 0; i < 61; ++i) {
        std::string n = norm(kBrotherPalette[i].name);
        std::string code = norm(kBrotherPalette[i].catalog_code);
        if ((!n.empty() && (q.find(n) != std::string::npos || n.find(q) != std::string::npos)) ||
            (!code.empty() && code != "000" && q.find(code) != std::string::npos)) {
            out_entry = kBrotherPalette[i];
            return true;
        }
    }
    return false;
}

ThreadColorEntry nearest_thread_color(ColorRGB rgb, ThreadBrand brand) {
    if (brand == ThreadBrand::Brother) {
        uint8_t idx = nearest_brother_palette_index(rgb);
        const auto& b = kBrotherPalette[(idx - 1) % 64];
        return {ThreadBrand::Brother, "Brother", b.catalog_code, b.name, b.rgb};
    }

    const ThreadColorEntry* table = nullptr;
    size_t count = 0;
    if (brand == ThreadBrand::MadeiraPolyneon) {
        table = kMadeiraPolyneon;
        count = sizeof(kMadeiraPolyneon) / sizeof(kMadeiraPolyneon[0]);
    } else if (brand == ThreadBrand::MadeiraRayon) {
        table = kMadeiraRayon;
        count = sizeof(kMadeiraRayon) / sizeof(kMadeiraRayon[0]);
    } else {
        table = kDmcPalette;
        count = sizeof(kDmcPalette) / sizeof(kDmcPalette[0]);
    }

    LabColor target = rgb_to_lab(rgb);
    float best_dist_sq = std::numeric_limits<float>::max();
    size_t best_i = 0;
    for (size_t i = 0; i < count; ++i) {
        LabColor cand = rgb_to_lab(table[i].rgb);
        float dL = target.L - cand.L;
        float da = target.a - cand.a;
        float db = target.b - cand.b;
        float dist_sq = dL * dL + da * da + db * db;
        if (dist_sq < best_dist_sq) {
            best_dist_sq = dist_sq;
            best_i = i;
        }
    }
    return table[best_i];
}

bool find_thread_color(const std::string& query, ThreadColorEntry& out_entry) {
    auto norm = [](std::string s) {
        std::string r;
        for (unsigned char c : s) {
            if (std::isalnum(c)) r.push_back(static_cast<char>(std::tolower(c)));
        }
        return r;
    };

    std::string q = norm(query);
    if (q.empty()) return false;

    auto search_table = [&](const ThreadColorEntry* table, size_t count, const std::string& sub_q) -> bool {
        if (sub_q.empty()) return false;
        // 1. Exact code or name match
        for (size_t i = 0; i < count; ++i) {
            std::string code = norm(table[i].catalog_code);
            std::string name = norm(table[i].name);
            if (sub_q == code || sub_q == name || sub_q == (code + name) || sub_q == (name + code)) {
                out_entry = table[i];
                return true;
            }
        }
        // 2. Substring match on name
        for (size_t i = 0; i < count; ++i) {
            std::string name = norm(table[i].name);
            if (!name.empty() && (sub_q.find(name) != std::string::npos || name.find(sub_q) != std::string::npos)) {
                out_entry = table[i];
                return true;
            }
        }
        return false;
    };

    constexpr size_t kPolyCount = sizeof(kMadeiraPolyneon) / sizeof(kMadeiraPolyneon[0]);
    constexpr size_t kRayonCount = sizeof(kMadeiraRayon) / sizeof(kMadeiraRayon[0]);
    constexpr size_t kDmcCount = sizeof(kDmcPalette) / sizeof(kDmcPalette[0]);

    // Check explicit brand prefixes first
    if (q.rfind("dmc", 0) == 0 && q.size() > 3) {
        if (search_table(kDmcPalette, kDmcCount, q.substr(3))) return true;
    }
    if (q.rfind("madeirarayo", 0) == 0 || q.rfind("rayon", 0) == 0) {
        std::string sub = (q.rfind("madeirarayo", 0) == 0)
            ? (q.rfind("madeirarayon", 0) == 0 ? q.substr(12) : q.substr(11))
            : q.substr(5);
        if (search_table(kMadeiraRayon, kRayonCount, sub)) return true;
    }
    if (q.rfind("madeirapolyneon", 0) == 0 || q.rfind("polyneon", 0) == 0) {
        std::string sub = (q.rfind("madeirapolyneon", 0) == 0) ? q.substr(15) : q.substr(8);
        if (search_table(kMadeiraPolyneon, kPolyCount, sub)) return true;
    }
    if (q.rfind("madeira", 0) == 0 && q.size() > 7) {
        std::string sub = q.substr(7);
        if (search_table(kMadeiraPolyneon, kPolyCount, sub)) return true;
        if (search_table(kMadeiraRayon, kRayonCount, sub)) return true;
    }

    // Try Brother first (preserves existing behavior for Brother names/codes)
    BrotherThreadEntry br{};
    if (find_brother_thread(query, br)) {
        out_entry = {ThreadBrand::Brother, "Brother", br.catalog_code, br.name, br.rgb};
        return true;
    }

    // Fallback across Madeira Polyneon, Madeira Rayon, and DMC
    if (search_table(kMadeiraPolyneon, kPolyCount, q)) return true;
    if (search_table(kMadeiraRayon, kRayonCount, q)) return true;
    if (search_table(kDmcPalette, kDmcCount, q)) return true;
    return false;
}

} // namespace eatstitch
