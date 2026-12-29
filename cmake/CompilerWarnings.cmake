# Strict zero-warning policy for all first-party targets.
# Third-party targets are linked as SYSTEM includes and never inherit these flags.

function(aimtrainer_apply_strict_warnings target_name)
    if(MSVC)
        set(_aimtrainer_msvc_warnings
            /W4
            /permissive-
            /Zc:__cplusplus
            /w14242
            /w14254
            /w14263
            /w14265
            /w14287
            /w14296
            /w14311
            /w14545
            /w14546
            /w14547
            /w14549
            /w14555
            /w14640
            /w14826
            /w14905
            /w14906
            /w14928
        )
        target_compile_options(${target_name} PRIVATE
            "$<$<COMPILE_LANGUAGE:C,CXX>:${_aimtrainer_msvc_warnings}>"
        )
        if(AIMTRAINER_WARNINGS_AS_ERRORS)
            target_compile_options(${target_name} PRIVATE
                "$<$<COMPILE_LANGUAGE:C,CXX>:/WX>"
            )
        endif()
    else()
        set(_aimtrainer_gnu_warnings
            -Wall
            -Wextra
            -Wpedantic
            -Wshadow
            -Wnon-virtual-dtor
            -Wcast-align
            -Wunused
            -Woverloaded-virtual
            -Wconversion
            -Wsign-conversion
            -Wdouble-promotion
            -Wformat=2
            -Wimplicit-fallthrough
        )
        target_compile_options(${target_name} PRIVATE
            "$<$<COMPILE_LANGUAGE:C,CXX>:${_aimtrainer_gnu_warnings}>"
        )
        if(AIMTRAINER_WARNINGS_AS_ERRORS)
            target_compile_options(${target_name} PRIVATE
                "$<$<COMPILE_LANGUAGE:C,CXX>:-Werror>"
            )
        endif()
    endif()
endfunction()
