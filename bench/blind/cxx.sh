#!/bin/bash
# Stands in for gcc and g++ in the sandbox. Adds what a build of the study needs after the project's own flags.
name=${0##*/}
add=($STUDY_FLAGS -Wno-error)
if [[ $name == *++ && -n $STUDY_CXX20 ]]; then
    standard=
    for argument; do [[ $argument == -std=* ]] && standard=${argument#-std=}; done
    case $standard in
        c++2[0-9a-c]|gnu++2[0-9a-c]) ;;
        c++*) add+=(-std=c++20) ;;
        *) add+=(-std=gnu++20) ;;
    esac
fi
[[ $name == *++ && -d /study/vibes ]] && add+=(-isystem /study/vibes)
exec "/usr/bin/$name" "$@" "${add[@]}"
