#!/bin/sh
# Role: install what builds the published Linux version, in an Ubuntu 22.04 container.
# Receives: nothing. To run as root.
# Produces: the tools, and LLVM 23 from apt.llvm.org, the site of the LLVM project.
#
# Why an old Ubuntu: a program works with the C library of its computer only if this library is at
# least as recent as the one it was built with.

set -e
export DEBIAN_FRONTEND=noninteractive
apt-get -qq update
apt-get -qq install -y --no-install-recommends ca-certificates curl gnupg git make gcc g++ \
    cmake ninja-build xz-utils libssl-dev zlib1g-dev libzstd-dev python3 openssl

# Only this key, even if the file contains others one day.
key=6084F3CF814B57C1CF12EFD515CF4D18AF4F7421
mkdir -p /etc/apt/keyrings
curl -sSfL https://apt.llvm.org/llvm-snapshot.gpg.key -o /tmp/llvm.key
gpg -q --batch --import /tmp/llvm.key
gpg -q --batch --export "$key" >/etc/apt/keyrings/llvm.gpg
[ -s /etc/apt/keyrings/llvm.gpg ]
echo "deb [signed-by=/etc/apt/keyrings/llvm.gpg] https://apt.llvm.org/jammy/" \
    "llvm-toolchain-jammy-23 main" >/etc/apt/sources.list.d/llvm.list
apt-get -qq update
apt-get -qq install -y --no-install-recommends llvm-23-dev
