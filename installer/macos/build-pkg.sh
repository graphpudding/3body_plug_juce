#!/usr/bin/env bash
# Builds the macOS installer package for ThreeBody MIDI.
#
#   installer/macos/build-pkg.sh <ThreeBody MIDI.vst3> <version> <output dir>
#
# The package installs, for every user:
#   VST3  /Library/Audio/Plug-Ins/VST3   (Ableton, Bitwig, Cubase, Reaper…)
#
# The plugin is arm64 only (3D scene: Filament has no prebuilt x86_64 macOS libraries);
# PKG_ARCHS overrides that. PKG_NAME / PKG_TITLE / PKG_ID rename the package.
#
# With INSTALLER_IDENTITY set (and optionally KEYCHAIN) the package is signed
# with that Developer ID Installer identity; CI then notarizes and staples it.
# Without it the package is unsigned and Gatekeeper asks for "Open Anyway".
set -euo pipefail

vst3=$1
version=$2
out_dir=$3
archs=${PKG_ARCHS:-arm64}

identifier=${PKG_ID:-com.nexoramusic.threebody.installer}
name=${PKG_NAME:-3BodyMIDI}
title=${PKG_TITLE:-ThreeBody MIDI}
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

dist="$work/distribution.xml"
productbuild --synthesize "${packages[@]}" "$dist"

# A title for the installer window.
sed -i '' "s|<installer-gui-script minSpecVersion=\"1\">|<installer-gui-script minSpecVersion=\"1\"><title>$title $version</title>|" \
    "$dist"

# Say which Macs the plugin is for. Without it, Installer on Apple Silicon
# may take the package for Intel only and ask for Rosetta first.
if grep -q 'hostArchitectures=' "$dist"; then
    perl -0pi -e "s|hostArchitectures=\"[^\"]*\"|hostArchitectures=\"$archs\"|" "$dist"
elif grep -q '<options ' "$dist"; then
    perl -0pi -e "s|<options |<options hostArchitectures=\"$archs\" |" "$dist"
else
    perl -0pi -e "s|(<installer-gui-script[^>]*>)|\$1\n    <options hostArchitectures=\"$archs\"/>|" "$dist"
fi

if ! grep -q "hostArchitectures=\"$archs\"" "$dist"; then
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
