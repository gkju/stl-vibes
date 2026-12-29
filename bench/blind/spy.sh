#!/bin/bash
# Stands in for cmake and meson while debian/rules runs: writes down the arguments and the variables, and builds nothing.
{ echo "${0##*/}"; printf '%s\n' "$@"; echo =; env -0 | tr '\n\0' ' \n'; } > /study/build/options
exit 1
