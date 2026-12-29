# PohonMC Launcher Nix Packaging

This repository is a flake which builds PohonMC Launcher. The `prismlauncher` package in nixpkgs is upstream Prism Launcher, not PohonMC.

The attribute names are still `prismlauncher` and `prismlauncher-unwrapped`, but the program they install is `pohonmc`.

No binary cache for PohonMC is configured in this repository (the substituter in `flake.nix` is upstream Prism's), so expect Nix to build the launcher from source. You do not need `--accept-flake-config`.

## With flakes

### Installing the package directly

Add `github:kodin00/PohonMC` to your flake inputs and use its `packages` output.

```nix
{
  inputs = {
    nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

    pohonmc = {
      url = "github:kodin00/PohonMC";

      # Optional: build against the same nixpkgs revision as the rest of your flake
      # inputs.nixpkgs.follows = "nixpkgs";
    };
  };

  outputs =
    { nixpkgs, pohonmc, ... }:
    {
      nixosConfigurations.foo = nixpkgs.lib.nixosSystem {
        modules = [
          ./configuration.nix

          (
            { pkgs, ... }:
            {
              environment.systemPackages = [ pohonmc.packages.${pkgs.system}.prismlauncher ];
            }
          )
        ];
      };
    };
}
```

### Using the overlay

To build PohonMC with your system's packages, add the overlay to your nixpkgs instance instead.

> [!WARNING]
> The overlay replaces the `prismlauncher` and `prismlauncher-unwrapped` attributes of nixpkgs, so
> `pkgs.prismlauncher` becomes PohonMC.

```nix
{
  inputs = {
    nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";
    pohonmc.url = "github:kodin00/PohonMC";
  };

  outputs =
    { nixpkgs, pohonmc, ... }:
    {
      nixosConfigurations.foo = nixpkgs.lib.nixosSystem {
        modules = [
          ./configuration.nix

          (
            { pkgs, ... }:
            {
              nixpkgs.overlays = [ pohonmc.overlays.default ];

              environment.systemPackages = [ pkgs.prismlauncher ];
            }
          )
        ];
      };
    };
}
```

### Running or installing ad hoc

```shell
nix run github:kodin00/PohonMC

nix shell github:kodin00/PohonMC

nix profile install github:kodin00/PohonMC
```

## Without flakes

`default.nix` uses flake-compat, so the same outputs work without flakes.

### Installing the package directly (`fetchTarball`)

```nix
{ pkgs, ... }:
{
  environment.systemPackages = [
    (import (
      builtins.fetchTarball "https://github.com/kodin00/PohonMC/archive/develop.tar.gz"
    )).packages.${pkgs.system}.prismlauncher
  ];
}
```

### Using the overlay (`fetchTarball`)

```nix
{ pkgs, ... }:
{
  nixpkgs.overlays = [
    (import (
      builtins.fetchTarball "https://github.com/kodin00/PohonMC/archive/develop.tar.gz"
    )).overlays.default
  ];

  environment.systemPackages = [ pkgs.prismlauncher ];
}
```

### Installing with `nix-env`

Add this repository as a channel and install its default package.

```shell
nix-channel --add https://github.com/kodin00/PohonMC/archive/develop.tar.gz pohonmc

nix-channel --update pohonmc

nix-env -iA pohonmc.default
```

## Package variants

- `prismlauncher` (also the default): the launcher, wrapped with what it and Minecraft need at run time
- `prismlauncher-unwrapped`: a minimal build, for setting up the run-time environment yourself

### Customizing the wrapped package

The wrapped package (`prismlauncher`) has these parameters (`nix/wrapper.nix`).

| Parameter | Default | Effect |
| --- | --- | --- |
| `additionalLibs` | `[ ]` | Libraries added to `LD_LIBRARY_PATH` on Linux |
| `additionalPrograms` | `[ ]` | Programs added to `PATH` on Linux |
| `controllerSupport` | `isLinux` | Controller support. Linux only: `true` elsewhere is an error. |
| `gamemodeSupport` | `isLinux` | [Feral GameMode](https://github.com/FeralInteractive/gamemode) support on Linux |
| `jdks` | `[ jdk25 jdk21 jdk17 jdk8 ]` | Java runtimes added to `POHONMC_JAVA_PATHS` |
| `msaClientID` | `null` | Client ID for Microsoft sign-in. Changing it rebuilds the launcher. |
| `textToSpeechSupport` | `isLinux` | Text to speech support. Linux only: `true` elsewhere is an error. |
