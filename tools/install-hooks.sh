#!/bin/sh
# Installs the repo's git hooks (run once per clone).
git config core.hooksPath tools/hooks
echo "hooks installed: core.hooksPath=tools/hooks"
