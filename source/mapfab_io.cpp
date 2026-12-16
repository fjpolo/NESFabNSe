#include "mapfab_io.h"
#include "json.hpp"
#include "lodepng/lodepng.h"
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

namespace fs = std::filesystem;
using json = nlohmann::json;

static bool load_chr_from_png(const fs::path &png_path, uint8_t chr[64][8][8]) {
    std::vector<unsigned char> img;
    unsigned w = 0, h = 0;
    if (lodepng::decode(img, w, h, png_path.string()) != 0) return false;
    if (w < 8 || h < 8) return false;
    int cols = (int)(w / 8);
    int rows = (int)(h / 8);
    int t = 0;
    for (int ty = 0; ty < rows && t < 64; ty++) {
        for (int tx = 0; tx < cols && t < 64; tx++) {
            for (int y = 0; y < 8; y++) {
                for (int x = 0; x < 8; x++) {
                    size_t idx = ((size_t)(ty * 8 + y) * w + (size_t)(tx * 8 + x)) * 4;
                    int lum = (img[idx] * 30 + img[idx + 1] * 59 + img[idx + 2] * 11) / 100;
                    chr[t][y][x] = (uint8_t)(lum >> 6);
                }
            }
            t++;
        }
    }
    return true;
}

bool mapfab_load_file(const char *path, MapFabProject *out) {
    std::memset(out, 0, sizeof(*out));
    std::snprintf(out->loaded_path, sizeof(out->loaded_path), "%s", path);

    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) return false;
    size_t sz = (size_t)ifs.tellg();
    ifs.seekg(0);
    std::vector<uint8_t> buf(sz);
    ifs.read((char *)buf.data(), (std::streamsize)sz);
    if (sz < 8) return false;

    fs::path base_dir = fs::path(path).parent_path();

    /* JSON MapFab format */
    if (buf[0] == '{') {
        try {
            json data = json::parse(buf.begin(), buf.end());
            if (data.contains("chr") && data["chr"].is_array() && !data["chr"].empty()) {
                std::string rel = data["chr"][0].value("path", "");
                if (!rel.empty()) out->has_chr = load_chr_from_png(base_dir / rel, out->chr);
            }
            if (data.contains("levels") && data["levels"].is_array()) {
                int li = 0;
                for (auto const &lv : data["levels"]) {
                    if (li >= 8) break;
                    int w = std::min(32, lv.value("w", 16));
                    int h = std::min(30, lv.value("h", 15));
                    out->level_w[li] = w;
                    out->level_h[li] = h;
                    if (lv.contains("tiles") && lv["tiles"].is_array()) {
                        int fw = lv.value("w", 16);
                        auto const &arr = lv["tiles"];
                        for (int y = 0; y < h; y++) {
                            for (int x = 0; x < w; x++) {
                                size_t i = (size_t)y * (size_t)fw + (size_t)x;
                                if (i < arr.size()) out->tiles[li][y][x] = (uint8_t)(arr[i].get<int>() & 63);
                            }
                        }
                    }
                    li++;
                }
                out->num_levels = li > 0 ? li : 1;
            }
            return true;
        } catch (...) {
            return false;
        }
    }

    /* Binary MapFab format ("MapFab\0" + version) */
    if (std::memcmp(buf.data(), "MapFab", 7) != 0) return false;
    size_t pos = 8;
    auto get8 = [&](bool adj = false) -> unsigned {
        if (pos >= sz) return 0;
        unsigned v = buf[pos++];
        return (adj && v == 0) ? 256 : v;
    };
    auto get_str = [&]() -> std::string {
        std::string s;
        while (pos < sz) {
            char c = (char)buf[pos++];
            if (c == '\0') break;
            s.push_back(c);
        }
        return s;
    };

    get_str(); /* collisions path */
    unsigned num_chr = get8(true);
    for (unsigned i = 0; i < num_chr; i++) {
        get_str(); /* name */
        std::string p = get_str();
        if (i == 0 && !p.empty()) out->has_chr = load_chr_from_png(base_dir / p, out->chr);
    }

    unsigned num_pal = get8(true);
    (void)num_pal;
    pos += 256 * 25; /* skip palette table */

    unsigned num_mt = get8(true);
    std::vector<uint8_t> first_mt_nw(256, 0), first_mt_col(256, 0), first_mt_attr(256, 0);
    for (unsigned i = 0; i < num_mt; i++) {
        get_str(); get_str();
        get8(); /* palette */
        unsigned n = get8(true);
        std::vector<uint8_t> tiles(32 * 32), attrs(256), cols(256);
        for (auto &b : tiles) b = (uint8_t)get8();
        for (auto &b : attrs) b = (uint8_t)get8();
        for (auto &b : cols)  b = (uint8_t)get8();
        if (i == 0) {
            for (unsigned y = 0; y < 16; y++) {
                for (unsigned x = 0; x < 16; x++) {
                    unsigned idx = y * 16 + x;
                    if (idx < n) first_mt_nw[idx] = tiles[x * 2 + y * 64];
                }
            }
            first_mt_attr = attrs;
            first_mt_col = cols;
        }
    }

    unsigned num_oc = get8(true);
    for (unsigned i = 0; i < num_oc; i++) {
        get_str(); get8(); get8(); get8();
        unsigned nf = get8();
        for (unsigned j = 0; j < nf; j++) { get_str(); get_str(); }
    }

    unsigned num_lv = get8(true);
    int li = 0;
    for (unsigned i = 0; i < num_lv && pos < sz; i++) {
        get_str(); get_str(); get_str();
        get8(); /* palette */
        get_str(); /* mt name */
        int w = (int)get8(true);
        int h = (int)get8(true);
        std::vector<uint8_t> lt((size_t)w * (size_t)h);
        for (auto &b : lt) b = (uint8_t)get8();

        if (li < 8) {
            out->level_w[li] = std::min(32, w);
            out->level_h[li] = std::min(30, h);
            for (int y = 0; y < out->level_h[li]; y++) {
                for (int x = 0; x < out->level_w[li]; x++) {
                    uint8_t mt = lt[(size_t)y * (size_t)w + (size_t)x];
                    out->tiles[li][y][x] = first_mt_nw[mt] & 63;
                    out->solid[li][y][x] = first_mt_col[mt] ? 1 : 0;
                    out->attr[li][y][x] = first_mt_attr[mt] & 3;
                }
            }
            li++;
        }

        unsigned num_obj = get8();
        num_obj |= get8() << 8;
        for (unsigned o = 0; o < num_obj; o++) {
            get_str();
            get8(); get8(); get8(); get8();
            unsigned nf = get8();
            for (unsigned f = 0; f < nf; f++) get_str();
        }
    }
    out->num_levels = li > 0 ? li : 1;
    return true;
}

bool mapfab_save_json(const char *path, const MapFabProject *proj, const char *chr_rel_path) {
    json j;
    j["version"] = 2;
    j["collisions_path"] = "";
    j["chr"] = json::array({{{"name", "chr"}, {"path", chr_rel_path}}});
    j["palettes"] = json::array();
    j["metatiles"] = json::array();
    j["object_classes"] = json::array();
    j["levels"] = json::array();
    int n = proj->num_levels > 0 ? proj->num_levels : 8;
    for (int s = 0; s < n && s < 8; s++) {
        json lv;
        lv["name"] = "level_" + std::to_string(s);
        lv["chr"] = "chr";
        lv["palette"] = 0;
        lv["metatiles"] = "";
        lv["w"] = 32;
        lv["h"] = 30;
        std::vector<int> flat;
        flat.reserve(32 * 30);
        for (int y = 0; y < 30; y++)
            for (int x = 0; x < 32; x++)
                flat.push_back((int)proj->tiles[s][y][x]);
        lv["tiles"] = flat;
        lv["objects"] = json::array();
        j["levels"].push_back(lv);
    }
    std::ofstream ofs(path);
    if (!ofs) return false;
    ofs << j.dump(2);
    return true;
}

