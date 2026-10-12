# Build-time generation of the ROM waveform tables (Voice/Preset roadmap
# Stage 8b). scripts/gen_rom_waveforms.py writes one translation unit of
# `const int16_t` tables; nothing generated is committed.
#
#   wavex_rom_waveform_source(<out-var>)
#
# Sets <out-var> to the generated .cpp (in the calling directory's binary
# directory) and registers the command that produces it. Add the file to the
# target's sources in the same directory. Needs `python3` on PATH, which both
# the devcontainer and the host test environments have.
function(wavex_rom_waveform_source out_var)
    get_filename_component(repo_root
        "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../../.." ABSOLUTE)
    set(generator "${repo_root}/scripts/gen_rom_waveforms.py")
    set(output "${CMAKE_CURRENT_BINARY_DIR}/rom_waveform_tables.cpp")
    add_custom_command(
        OUTPUT "${output}"
        COMMAND python3 "${generator}" "${output}"
        DEPENDS "${generator}"
        COMMENT "Generating ROM waveform tables"
        VERBATIM)
    set(${out_var} "${output}" PARENT_SCOPE)
endfunction()
