#!/bin/sh

while IFS= read -r line || [ -n "$line" ]; do
    if [ -n "$line" ]; then
        ./mini_fs $line
    fi
done < tests/commands.txt