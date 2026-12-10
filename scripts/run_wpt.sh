#!/bin/sh
# Runs LibVeyra against web-platform-tests' CSS parsing pages (declarations and selectors).
#
#   scripts/run_wpt.sh [wpt-checkout-dir] [-v] [-f substring]
#
# The checkout is a blobless, sparse clone (about 50 MB) made on first use. Pass -v for every
# disagreement, -f to keep only the pages whose path contains the substring.
set -eu
here=$(cd "$(dirname "$0")/.." && pwd)
dir=${1:-"$here/build/wpt"}
[ $# -gt 0 ] && shift
if [ ! -d "$dir/.git" ]; then
    git clone --depth 1 --filter=blob:none --sparse https://github.com/web-platform-tests/wpt.git "$dir"
    git -C "$dir" sparse-checkout set --no-cone '/css/*/parsing/' '/css/selectors/' '/css/support/' '/resources/' '/scroll-animations/'
fi
# checkouts made before scroll-animations was added
git -C "$dir" sparse-checkout list | grep -q '^/scroll-animations/$' || git -C "$dir" sparse-checkout add '/scroll-animations/'
echo "WPT revision: $(git -C "$dir" rev-parse HEAD)"
cmake -S "$here" -B "$here/build" >/dev/null
cmake --build "$here/build" --target wpt_parsing -j"$(nproc)" >/dev/null
python3 -I "$here/scripts/wpt_extract.py" "$dir" "$here/build/wpt_cases.tsv"
exec "$here/build/wpt_parsing" "$here/build/wpt_cases.tsv" "$@"
