#include "nesfab_api.h"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

#include "file.hpp"
#include "options.hpp"
#include "parser.hpp"
#include "pass1.hpp"
#include "thread.hpp"
#include "ram.hpp"
#include "ram_alloc.hpp"
#include "rom_alloc.hpp"
#include "rom_prune.hpp"
#include "runtime.hpp"
#include "rom_link.hpp"
#include "rom_dummy.hpp"
#include "ram_init.hpp"
#include "cg_isel.hpp"
#include "text.hpp"
#include "compiler_error.hpp"
#include "string.hpp"
#include "macro.hpp"
#include "guard.hpp"

namespace fs = std::filesystem;

static std::string trim_str(std::string s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

static int opt_bool_def(std::string view, std::string_view def_val) {
    for (auto &c : view) c = (char)std::tolower((unsigned char)c);
    if (view == "0" || view == "false" || view == "off") return 0;
    if (view == "1" || view == "true" || view == "on") return 1;
    if (view == def_val) return -1;
    return -2;
}

static void parse_cfg_file(const fs::path &cfg_full, int depth = 0) {
    if (depth > 16) throw std::runtime_error("Configuration files nested too deeply.");
    std::ifstream ifs(cfg_full.string());
    if (!ifs) throw std::runtime_error(fmt("Unable to open cfg: %", cfg_full.string()));

    fs::path dir = cfg_full.parent_path();
    std::string line;
    while (std::getline(ifs, line)) {
        size_t hash = line.find('#');
        if (hash != std::string::npos) line = line.substr(0, hash);
        line = trim_str(line);
        if (line.empty()) continue;

        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = trim_str(line.substr(0, eq));
        std::string val = trim_str(line.substr(eq + 1));

        if (key == "input") {
            fs::path p(val);
            std::string ext = p.extension().string();
            if (ext == ".fab") {
                _options.source_names.push_back({p, dir});
            } else if (ext == ".macrofab") {
                fs::path tmp = p; tmp.replace_extension();
                _options.macro_names.insert({tmp.filename().string(), {p, dir}});
            } else if (ext == ".cfg") {
                parse_cfg_file(dir / p, depth + 1);
            }
        } else if (key == "code-dir") {
            _options.code_dirs.push_back(dir / fs::path(val));
        } else if (key == "resource-dir") {
            _options.resource_dirs.push_back(dir / fs::path(val));
        } else if (key == "nesfab-dir") {
            _options.nesfab_dirs.push_back(dir / fs::path(val));
        } else if (key == "output") {
            _options.output_file = (dir / fs::path(val)).string();
        } else if (key == "mapper") {
            _options.raw_mn = val;
        } else if (key == "mirroring") {
            _options.raw_mm = val;
        } else if (key == "system") {
            _options.raw_system = val;
        } else if (key == "prg-size") {
            _options.raw_mp = (unsigned)std::stoul(val);
        } else if (key == "chr-size") {
            _options.raw_mc = (unsigned)std::stoul(val);
        } else if (key == "sector-size") {
            _options.raw_sector = (unsigned)std::stoul(val);
        } else if (key == "sram-size") {
            _options.sram_size = (unsigned)std::stoul(val);
        } else if (key == "controllers") {
            _options.controllers = std::stoi(val);
        } else if (key == "sram") {
            std::string s = val;
            for (auto &c : s) c = (char)std::tolower((unsigned char)c);
            if (s == "volatile") _options.raw_sram = SRAM_ON_VOLATILE;
            else if (s == "persistent") _options.raw_sram = SRAM_ON_PERSISTENT;
            else {
                int b = opt_bool_def(s, "default");
                if (b == -1) _options.raw_sram = SRAM_DEFAULT;
                else if (b == 0) _options.raw_sram = SRAM_OFF;
                else if (b == 1) _options.raw_sram = SRAM_ON_DEFAULT;
            }
        } else if (key == "bus-conflicts") {
            int b = opt_bool_def(val, "default");
            if (b == -1) _options.raw_bus_conflicts = BUSC_DEFAULT;
            else if (b == 0) _options.raw_bus_conflicts = BUSC_NEVER;
            else if (b == 1) _options.raw_bus_conflicts = BUSC_ALWAYS;
        }
    }
}

extern "C" bool nesfab_compile_cfg(const char *cfg_path, char *out_nes_path, int out_sz, char *err_buf, int err_sz) {
    try {
        _options = options_t{};
        _options.num_threads = 1;
        _options.nesfab_dirs.push_back(fs::path("romfs:/"));

        fs::path cfg_p(cfg_path);
        parse_cfg_file(cfg_p);
        if (_options.output_file.empty()) {
            fs::path def_out = cfg_p;
            def_out.replace_extension(".nes");
            _options.output_file = def_out.string();
        }
        if (out_nes_path && out_sz > 0) {
            std::snprintf(out_nes_path, (size_t)out_sz, "%s", _options.output_file.c_str());
        }

        auto get_mirroring = []() {
            if (_options.raw_mm.empty()) return MIRROR_NONE;
            if (_options.raw_mm == "H") return MIRROR_H;
            if (_options.raw_mm == "V") return MIRROR_V;
            if (_options.raw_mm == "4") return MIRROR_4;
            if (_options.raw_mm == "1") return MIRROR_1;
            return MIRROR_NONE;
        };

        mapper_params_t mp = {
            .mirroring = get_mirroring(),
            .prg_size = _options.raw_mp,
            .chr_size = _options.raw_mc,
            .bus_conflicts = _options.raw_bus_conflicts,
            .sram = _options.raw_sram,
            .sector_size = _options.raw_sector,
        };

        std::string mn = _options.raw_mn;
        for (auto &c : mn) c = (char)std::tolower((unsigned char)c);
        if (mn.empty() || mn == "nrom") _options.mapper = mapper_t::nrom(mp);
        else if (mn == "cnrom") _options.mapper = mapper_t::cnrom(mp);
        else if (mn == "anrom") _options.mapper = mapper_t::anrom(mp);
        else if (mn == "bnrom") _options.mapper = mapper_t::bnrom(mp);
        else if (mn == "gnrom") _options.mapper = mapper_t::gnrom(mp);
        else if (mn == "gtrom") _options.mapper = mapper_t::gtrom(mp);
        else if (mn == "189") _options.mapper = mapper_t::ines_189(mp);
        else if (mn == "mmc1") _options.mapper = mapper_t::mmc1(mp);
        else if (mn == "colordreams") _options.mapper = mapper_t::colordreams(mp);
        else if (mn == "unrom") _options.mapper = mapper_t::unrom(mp);
        else if (mn == "mmc3") _options.mapper = mapper_t::mmc3(mp);
        else if (mn == "30") _options.mapper = mapper_t::ines_30(mp);
        else if (mn == "mmc5") _options.mapper = mapper_t::mmc5(mp);
        else if (mn == "rainbow") _options.mapper = mapper_t::rainbow(mp);
        else _options.mapper = mapper_t::nrom(mp);

        _options.nes_system = NES_SYSTEM_NTSC;
        _options.num_fab = _options.source_names.size();
        for (auto const &pair : _options.macro_names) {
            _options.source_names.push_back(pair.second);
        }

        global_t::init();
        set_compiler_phase(PHASE_PARSE_MACROS);
        set_compiler_phase(PHASE_PARSE);
        std::atomic<unsigned> next_file_i = 0;
        unsigned end_file_i = _options.num_fab;
        do {
            while (next_file_i < end_file_i) {
                unsigned fi = next_file_i++;
                file_contents_t file(fi);
                parse<pass1_t>(file);
            }
            auto pair = finalize_macros();
            next_file_i = pair.first;
            end_file_i = pair.second;
        } while (next_file_i < end_file_i);

        set_compiler_phase(PHASE_PARSE_CLEANUP);
        get_main_mode();
        global_t::parse_cleanup();
        set_compiler_phase(PHASE_COUNT_MEMBERS);
        global_t::count_members();
        set_compiler_phase(PHASE_GROUP_MEMBERS);
        group_t::group_members();
        global_t::group_members();
        set_compiler_phase(PHASE_RUNTIME);
        auto static_used_ram = alloc_runtime_ram();
        auto rom_allocator = alloc_runtime_rom();
        set_compiler_phase(PHASE_CHARMAP_GROUPS);
        charmap_t::set_all_group_data();
        set_compiler_phase(PHASE_CONVERT_STRINGS);
        sl_manager.convert_all();
        set_compiler_phase(PHASE_COMPRESS_STRINGS);
        sl_manager.compress_all();
        set_compiler_phase(PHASE_ORDER_RESOLVE);
        global_t::build_order();
        set_compiler_phase(PHASE_RESOLVE);
        global_t::resolve_all();
        set_compiler_phase(PHASE_ORDER_PRECHECK);
        global_t::build_order();
        set_compiler_phase(PHASE_PRECHECK);
        global_t::precheck_all();
        set_compiler_phase(PHASE_ORDER_COMPILE);
        global_t::build_order();
        set_compiler_phase(PHASE_COMPILE);
        global_t::compile_all();
        set_compiler_phase(PHASE_ALLOC_RAM);
        alloc_ram(nullptr, ~static_used_ram);
        set_compiler_phase(PHASE_RESET_PROC);
        create_reset_proc();
        set_reset_proc();
        set_compiler_phase(PHASE_ASM_GOTO_MODES);
        fn_t::implement_asm_goto_modes();
        set_compiler_phase(PHASE_INITIAL_VALUES);
        gen_group_var_inits();
        set_compiler_phase(PHASE_ROM_DUMMY);
        gen_rom_dummies();
        set_compiler_phase(PHASE_PREPARE_ALLOC_ROM);
        prune_rom_data();
        link_variables_optimize();
        alloc_rom(nullptr, rom_allocator);
        set_compiler_phase(PHASE_LINK);
        auto rom = write_rom();

        FILE *of = std::fopen(_options.output_file.c_str(), "wb");
        if (!of) throw std::runtime_error(fmt("Unable to open output %", _options.output_file));
        std::fwrite(rom.data(), rom.size(), 1, of);
        std::fclose(of);
        return true;
    } catch (std::exception &e) {
        if (err_buf && err_sz > 0) std::snprintf(err_buf, (size_t)err_sz, "%s", e.what());
        return false;
    }
}

