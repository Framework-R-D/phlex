# Jules - Phlex Development Environment

This directory contains the necessary tools to create a consistent and reproducible development environment for Jules, the AI software engineer, to work on the Phlex repository.

## Purpose

The primary goal of this setup is to provide a "clean slate" environment that mirrors the one Jules uses for development tasks. This allows Phlex developers to:

- Reliably test and debug the environment preparation script (`prepare-environment.sh`).
- Ensure that any changes to the environment setup will work as expected when provided to Jules.
- Onboard new developers who may need to interact with or configure Jules's environment.

## Local Development and Testing Workflow

To test or modify the environment preparation script, you should use the provided `Dockerfile` to create a local container.

### Prerequisites

- Podman (preferred) or Docker must be installed and running on your local
  machine.

### Steps

1. **Build the Image**

   From the root of the Phlex repository, run the following command to build
   the development image:

   ```bash
   podman build -t phlex-jules-dev -f dev/jules/Dockerfile .
   ```

   This creates a local image named `phlex-jules-dev` based on `ubuntu:24.04`,
   with a non-root user `jules` and passwordless `sudo` — a minimal,
   well-defined environment for running the preparation script.

2. **Run the Container**

   Start an interactive session inside the container, mounting your local Phlex
   repository into the container's workspace:

   ```bash
   podman run -it --rm --volume "$(pwd):/app" phlex-jules-dev /bin/bash
   ```

   You are now inside a shell in the container at the `/app` directory. Any
   changes you make to the repository files on your host machine will be
   immediately reflected inside the container.

3. **Run the Environment Preparation Script**

   From within the container, execute the script to test it:

   ```bash
   dev/jules/prepare-environment.sh
   ```

   If the script completes successfully, the environment is correctly
   configured.

## Standard Procedure for Jules

Do not rely on the bootstrap as a standard setup for build-dependent tasks. It passes `ci/spack.yaml` to Spack without rendering the compiler and architecture placeholders used by CI, and hardcodes the `x86_64_v3` target. Use a verified build environment and the [normal verification procedure](../../scripts/README.md#build-and-test-verification), or report that the task could not be built or tested.
