#!/bin/sh
# Downloads the published structures into $1. unodb needs the headers of Boost.
set -e
sh "$(dirname "$0")/../curves/fetch.sh" "$1"
cd "$1"
get() { git clone -q "https://github.com/$2" "$1" && git -C "$1" checkout -q "$3"; }
get unodb unodb-dev/unodb 7a0ebd6
get croaring RoaringBitmap/CRoaring df523c2
