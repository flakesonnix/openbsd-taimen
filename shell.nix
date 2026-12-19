# Development shell — host stays untouched (NixOS workstation).
#
#   nix develop
#   # or one-shot:
#   nix shell nixpkgs#android-tools nixpkgs#dtc nixpkgs#python3 ...
#
# Contains only read-only diagnostic + build-reference tooling.
# Nothing in this shell flashes or unlocks anything; device commands
# are run manually per docs/debugging.md.
{ pkgs ? import <nixpkgs> { } }:

pkgs.mkShell {
  name = "openbsd-taimen";

  packages = with pkgs; [
    android-tools        # adb + fastboot (read-only use only, see README)
    dtc                  # device tree compiler
    (python3.withPackages (ps: [ ps.lz4 ]))  # tools/bootimg_info.py LZ4 sniffing
    git
    qemu                 # qemu-system-aarch64 for early kernel bring-up trials
    # ARM64 cross toolchain for reference/bootloader experimentation.
    # Note: the OpenBSD kernel itself is normally built on/for OpenBSD
    # with its own clang; see docs/architecture.md.
    gcc-arm-embedded     # bare-metal ARM GCC (bootloader experiments)
  ];

  shellHook = ''
    echo "openbsd-taimen dev shell"
    echo "  adb/fastboot: $(command -v adb || echo missing)  (read-only diagnostics only)"
    echo "Phase A: research only — do NOT unlock/flash. See README.md."
  '';
}
