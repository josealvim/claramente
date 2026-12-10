#!/usr/bin/env bash
# build.sh — compile claramente
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"

cc -Wall -Wextra -pedantic -Werror -std=c17 -o "${SCRIPT_DIR}/claramente" "${SCRIPT_DIR}/claramente.c"

echo "claramente: built ${SCRIPT_DIR}/claramente"