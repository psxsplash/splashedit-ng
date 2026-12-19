#!/bin/bash

# Files listed in .clang-format-ignore are skipped by clang-format itself.
cd /repository
find core src cli tools tests \( -name '*.c' -o -name '*.cc' -o -name '*.cpp' -o -name '*.h' -o -name '*.hh' -o -name '*.hpp' \) \
  -print | while read f ; do
  clang-format -i "$f"
  sed "s/ *$//" -i "$f"
done
