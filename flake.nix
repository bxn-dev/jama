{
  description = "Project development shell for C and C++";
  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs = { nixpkgs, ... }: let
    pkgs = nixpkgs.legacyPackages.x86_64-linux;
  in {
    devShells.x86_64-linux.default = pkgs.mkShell {
      # The header-aware clangd wrapper must precede the binary bundled with clang.
      packages = with pkgs; [ clang-tools clang cmake meson ninja ccache pkg-config biome ];
      CC = "clang";
      CXX = "clang++";
      CMAKE_C_COMPILER_LAUNCHER = "ccache";
      CMAKE_CXX_COMPILER_LAUNCHER = "ccache";
      CMAKE_EXPORT_COMPILE_COMMANDS = "ON";
    };
  };
}
