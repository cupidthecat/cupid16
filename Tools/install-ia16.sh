#!/bin/sh
set -eu

prefix=${1:?Usage: sh Tools/install-ia16.sh PATH}
archive=https://ppa.launchpadcontent.net/tkchia/build-ia16/ubuntu/pool/main
downloads="$prefix/packages"
mkdir -p "$downloads"

install_package()
{
    relative_path=$1
    sha=$2
    filename=${relative_path##*/}
    package="$downloads/$filename"
    if [ ! -f "$package" ]; then
        curl --fail --silent --show-error --location --retry 2 \
            "$archive/$relative_path" --output "$package.part"
        mv "$package.part" "$package"
    fi
    (cd "$downloads" && printf '%s  %s\n' "$sha" "$filename" | sha256sum -c -)
    dpkg-deb -x "$package" "$prefix"
}

install_package \
    'b/binutils-ia16-elf/binutils-ia16-elf_2.39-20260423.22-ppa260423231~noble_amd64.deb' \
    '01112d3b45ac9ab04a750488caadb8c4855d99d95c7713c807dc34649c8c7c88'
install_package \
    'g/gcc-bootstraps-ia16-elf/gcc-bootstraps-ia16-elf_6.3.0-20261122.18-ppa261122181~noble_amd64.deb' \
    'a773d7cb8c5f9904b7736d67deb4194d9eb3eded705f3c2695c791905b9b26fe'
