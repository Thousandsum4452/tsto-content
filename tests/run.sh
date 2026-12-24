#!/bin/sh
# The tests, on a PC with gcc, zlib and Python 3.
set -e
cd "$(dirname "$0")/.."
OUT=$(mktemp -d)
CC="gcc -std=gnu11 -D_GNU_SOURCE -g -Wall -Wextra -Wno-format-truncation -Wno-unused-parameter -fsanitize=address,undefined"
$CC -o "$OUT/script" tests/test_script.c src/script.c src/log.c -lpthread
"$OUT/script"
$CC -o "$OUT/cli" tests/cli.c src/arrange.c src/index.c src/zip.c src/log.c -lz -lpthread
python3 -I tests/test.py "$OUT/cli"
$CC -o "$OUT/dl" tests/test_dl.c tests/plat_host.c src/job.c src/http.c src/md5.c src/wants.c src/script.c src/zip.c src/log.c -lz -lpthread
PORT=${PORT:-18766}
python3 -I tests/fake_ea.py "$OUT" $PORT > "$OUT/fake.txt" 2>&1 &
PID=$!
for i in 1 2 3 4 5 6 7 8 9 10; do grep -q READY "$OUT/fake.txt" && break; sleep 1; done
TSTO_DL_DIR="$OUT/card" TSTO_TEST_ROOT="$OUT" "$OUT/dl" || { kill $PID; exit 1; }
kill $PID
