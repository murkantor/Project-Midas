# Writes the function map crash reports name stack frames from
# (port/src/crash_report.c): `nm -n --defined-only` of the linked game, beside
# the exe as ProjectMidas.syms. Run as a POST_BUILD step:
#   cmake -DNM=<nm> -DIN=<exe> -DOUT=<syms> -P gen_syms.cmake
if(NOT NM OR NOT EXISTS "${NM}")
    find_program(NM_FALLBACK nm)
    set(NM "${NM_FALLBACK}")
endif()
if(NOT NM)
    message(WARNING "gen_syms: no nm found; crash reports will show addresses only")
    return()
endif()
execute_process(COMMAND "${NM}" -n --defined-only "${IN}"
                OUTPUT_FILE "${OUT}"
                RESULT_VARIABLE rc
                ERROR_QUIET)
if(NOT rc EQUAL 0)
    message(WARNING "gen_syms: ${NM} failed (${rc}); crash reports will show addresses only")
endif()
