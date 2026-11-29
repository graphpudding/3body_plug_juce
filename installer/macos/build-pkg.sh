#!/usr/bin/env bash
# Builds the macOS installer package for 3Body MIDI.
#
#   installer/macos/build-pkg.sh <3Body MIDI.vst3> <3Body MIDI CLAP.clap> <version> <output dir>
#
# The package installs, for every user:
#   VST3  /Library/Audio/Plug-Ins/VST3   (Ableton, Bitwig, Cubase, Reaper…)
#   CLAP  /Library/Audio/Plug-Ins/CLAP   (Bitwig, Reaper…)
#
# CLAP may be "-" (the 3D test build ships VST3 only). PKG_NAME / PKG_TITLE / PKG_ID
# rename the package (3Body MIDI 3D installs next to 3Body MIDI without clashing).
#
# With INSTALLER_IDENTITY set (and optionally KEYCHAIN) the package is signed
# with that Developer ID Installer identity; CI then notarizes and staples it.
# Without it the package is unsigned and Gatekeeper asks for "Open Anyway".
set -euo pipefail

vst3=$1
clap=$2
version=$3
out_dir=$4

identifier=${PKG_ID:-com.nexoramusic.threebody.installer}
name=${PKG_NAME:-3BodyMIDI}
title=${PKG_TITLE:-3Body MIDI}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

# One component package per plugin, each from a root holding just its bundle.
component() {
    local name=$1 bundle=$2 location=$3
    local root="$work/root-$name"

    mkdir -p "$root"
    cp -R "$bundle" "$root/"

    # Without this the installer "relocates": if a bundle with the same id
    # sits anywhere else on the disk, it updates that one instead.
    pkgbuild --analyze --root "$root" "$work/$name.plist"
    plutil -replace BundleIsRelocatable -bool NO "$work/$name.plist"

    pkgbuild --root "$root" \
             --component-plist "$work/$name.plist" \
             --identifier "$identifier.$name" \
             --version "$version" \
             --install-location "$location" \
             "$work/pkgs/$name.pkg"
}

mkdir -p "$work/pkgs" "$out_dir"

component vst3 "$vst3" /Library/Audio/Plug-Ins/VST3
packages=(--package "$work/pkgs/vst3.pkg")
if [[ $clap != "-" ]]; then
    component clap "$clap" /Library/Audio/Plug-Ins/CLAP
    packages+=(--package "$work/pkgs/clap.pkg")
fi

dist="$work/distribution.xml"
productbuild --synthesize "${packages[@]}" "$dist"

# A title for the installer window.
sed -i '' "s|<installer-gui-script minSpecVersion=\"1\">|<installer-gui-script minSpecVersion=\"1\"><title>$title $version</title>|" \
    "$dist"

# The plugins are universal. Without saying so, Installer on Apple Silicon
# may take the package for Intel only and ask for Rosetta first.
if grep -q 'hostArchitectures=' "$dist"; then
    perl -0pi -e 's|hostArchitectures="[^"]*"|hostArchitectures="arm64,x86_64"|' "$dist"
elif grep -q '<options ' "$dist"; then
    perl -0pi -e 's|<options |<options hostArchitectures="arm64,x86_64" |' "$dist"
else
    perl -0pi -e 's|(<installer-gui-script[^>]*>)|$1\n    <options hostArchitectures="arm64,x86_64"/>|' "$dist"
fi

if ! grep -q 'hostArchitectures="arm64,x86_64"' "$dist"; then
    echo "error: could not set hostArchitectures in distribution.xml" >&2
    cat "$dist" >&2
    exit 1
fi

# Signed when CI provides a Developer ID Installer identity; the plugins
# inside must already carry their Developer ID Application signature.
sign_args=()
if [[ -n ${INSTALLER_IDENTITY:-} ]]; then
    sign_args=(--sign "$INSTALLER_IDENTITY" --timestamp)
    if [[ -n ${KEYCHAIN:-} ]]; then
        sign_args+=(--keychain "$KEYCHAIN")
    fi
fi

productbuild --distribution "$dist" \
             --package-path "$work/pkgs" \
             ${sign_args[@]+"${sign_args[@]}"} \
             "$out_dir/$name-$version-macOS.pkg"
