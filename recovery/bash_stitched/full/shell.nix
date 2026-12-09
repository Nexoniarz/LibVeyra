{ pkgs ? import <nixpkgs> {} }:
let llvm = pkgs.llvmPackages_23; in
# Clang (LLVM 23), in ISO C11 / C++20 (the root CMakeLists turns the GNU dialects off).
# V8 is built with the same Clang (scripts/build_v8.sh): its build expects a recent one.
(pkgs.mkShell.override { stdenv = llvm.stdenv; }) {
  packages = with pkgs; [ cmake gnumake pkg-config gperf perl git
    libx11 libxext   # the x11 window backend
    openssl          # TLS for https://
    ninja python3 llvm.bintools llvm.llvm   # V8's build (gn is built from source at V8's pinned revision)
  ];
  COMPILER_RT = "${llvm.compiler-rt}";
  V8_HOST_LIBS = "${pkgs.stdenv.cc.cc.lib}/lib"; # libstdc++ for the tools V8's build runs
}
