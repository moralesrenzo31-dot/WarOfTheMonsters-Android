include(CheckIPOSupported)

check_ipo_supported(RESULT IPO_SUPPORTED OUTPUT IPO_ERROR)

function(EnableFastReleaseMode TargetName)
    message("> Enabling optimization for: ${TargetName}")
    if(PS2X_FAST_LINK AND NOT MSVC)
        if(PS2X_IS_ARM_TARGET)
            target_compile_options(${TargetName} PRIVATE
                -O3
                -DNDEBUG
                -fomit-frame-pointer
                -fno-math-errno
                -fno-trapping-math
                -ffunction-sections
                -fdata-sections
            )
        else()
            target_compile_options(${TargetName} PRIVATE -O2 -mavx2 -mbmi2 -mlzcnt -mpopcnt)
        endif()
        return()
    endif()
    if(PS2X_FAST_LINK)
        # Build de desenvolvimento: mesma otimizacao por arquivo, mas sem otimizacao de programa inteiro (/GL, /LTCG, IPO).
        # O link cai de ~25 min para segundos/minutos; o codigo fica um pouco mais lento (sem inline entre arquivos).
        if(MSVC)
            target_compile_options(${TargetName} PRIVATE
                $<$<CONFIG:Release>:/O2 /Ob2 /Oi /Gy /Gw /GF /Zc:inline /fp:fast /DNDEBUG /arch:AVX2 /GS- /Qspectre->)
            # WotM: PDB so com os simbolos publicos (sem /Zi) e .map, para o amostrador do host (PS2X_HOSTPROF) e os [CRASH]
            # darem nomes; /OPT:REF /OPT:ICF mantem o binario como sem /DEBUG
            get_target_property(_wotmType ${TargetName} TYPE)
            if(_wotmType STREQUAL "EXECUTABLE")
                target_link_options(${TargetName} PRIVATE
                    $<$<CONFIG:Release>:/DEBUG:FULL /OPT:REF /OPT:ICF /INCREMENTAL:NO /MAP>)
            endif()
        endif()
        return()
    endif()
    if(MSVC)
        target_compile_options(${TargetName} PRIVATE
            $<$<CONFIG:Release>:
                /O2 # speed
                /Ob2 # inline aggressively
                /Oi # intrinsics
                /GL # whole program opt
                /Gy # function-level linking
                /Gw # global data in COMDAT
                /GF # string pooling
                /Zc:inline # remove unreferenced inline
                /fp:fast # fast math (graphics friendly)
                /DNDEBUG
                /arch:AVX2 # Advanced Vector Extensions 2
                /GS- # Disable Buffer Security Check (faster)
                /Qspectre- # Disable Spectre mitigations (faster)
            >
        )

        if(TARGET ${TargetName})
            target_link_options(${TargetName} PRIVATE
                $<$<CONFIG:Release>:
                    /LTCG # link-time code generation
                    /OPT:REF # remove unreferenced
                    /OPT:ICF # fold identical COMDATs
                >
            )
        endif()
    endif()

    if(IPO_SUPPORTED)
        set_property(TARGET ${TargetName} PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
    else()
        message(WARNING "Interprocedural optimization not supported: ${ipo_error}")
    endif()
endfunction()