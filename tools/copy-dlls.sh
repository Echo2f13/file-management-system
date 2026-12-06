#!/bin/sh
# copy-dlls.sh - copies every MSYS2 DLL that the given programs need into a folder.
#
#   sh tools/copy-dlls.sh <folder> <program.exe or .dll> ...
#
# It reads the list of DLLs written inside each file ("DLL Name:" lines from objdump),
# copies the ones that come from /ucrt64/bin, and then does the same for those DLLs,
# until nothing new turns up (a breadth-first walk over the dependency graph).
# Windows' own DLLs (KERNEL32.dll, USER32.dll...) are not in /ucrt64/bin and are skipped.
#
# objdump only reads the files. The usual tool, ldd, starts the program under a
# debugger instead, and on some PCs it never finishes.

dest=$1
shift
todo="$*"
seen=" "
copied=0

while [ -n "$todo" ]; do
    set -- $todo
    file=$1
    shift
    todo="$*"
    for dll in $(objdump -p "$file" | sed -n 's/^[[:space:]]*DLL Name: //p' | tr -d '\r'); do
        key=$(printf '%s' "$dll" | tr 'A-Z' 'a-z')
        case "$seen" in *" $key "*) continue ;; esac
        seen="$seen$key "
        if [ -f "/ucrt64/bin/$dll" ]; then
            cp "/ucrt64/bin/$dll" "$dest/" || exit 1
            copied=$((copied + 1))
            todo="$todo /ucrt64/bin/$dll"
        fi
    done
done
echo "copied $copied DLLs to $dest"
