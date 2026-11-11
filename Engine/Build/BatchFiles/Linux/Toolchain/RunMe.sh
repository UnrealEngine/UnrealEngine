#!/bin/bash

set -eu

SCRIPT_DIR=$(cd "$(dirname "$BASH_SOURCE")" ; pwd)
SCRIPT_NAME=$(basename "$BASH_SOURCE")

Image=rockylinux:8

DOCKER_BUILD_DIR=/src/build

# https://stackoverflow.com/questions/23513045/how-to-check-if-a-process-is-running-inside-docker-container
# https://unix.stackexchange.com/questions/607695/how-to-check-if-its-docker-or-host-machine-inside-bash-script
# cgroups 2 busted the first way, attempting a new way here but may break again in the future
if ! [ -f "/.dockerenv" ]; then

  ##############################################################################
  # host commands
  ##############################################################################

  # zlib is only needed by the vanilla LLVM build, which is off by default.
  # See BUILD_VANILLA_LLVM in build_linux_toolchain.sh.
  #
  # This script is usually run under sudo, which resets the environment, so
  # pass the variable through sudo rather than exporting it beforehand:
  #   sudo BUILD_VANILLA_LLVM=1 ./RunMe.sh
  # Exporting it and then running sudo leaves it unset here, and the run
  # silently produces the default sysroot-only build.
  echo "BUILD_VANILLA_LLVM=${BUILD_VANILLA_LLVM:-0}"
  if [ "${BUILD_VANILLA_LLVM:-0}" = "1" ]; then
    ZLIB_PATH=../../../../../Engine/Source/ThirdParty/zlib/1.3/

    # Need to static link zlib for being able to compress debug files
    cp -rpvf $ZLIB_PATH ./
  fi

  ImageName=build_linux_toolchain

  # BUILD_VANILLA_LLVM has to be forwarded explicitly, because the container
  # does not inherit the host environment. Without -e, setting it on the host
  # guards the zlib copy above while build_linux_toolchain.sh inside the
  # container still sees the default of 0, leaving the fallback path
  # unreachable.
  DOCKER_ENV=(-e "BUILD_VANILLA_LLVM=${BUILD_VANILLA_LLVM:-0}")

  # Pin the container platform explicitly. Docker resolves ${Image} against the
  # local cache first, so whatever was last pulled under that tag wins, and an
  # arm64 image is easy to acquire accidentally. That matters here because the
  # .linux.config files leave CT_HOST unset, so crosstool-ng infers the host
  # from the container's architecture. An arm64 container therefore produces
  # arm64-hosted toolchains silently, running under qemu emulation, which turns
  # a multi-hour build into a multi-day one.
  #
  # The platform is overridable so that a genuine arm64 host can opt in
  # deliberately with DOCKER_PLATFORM=linux/arm64 ./RunMe.sh
  DOCKER_PLATFORM=${DOCKER_PLATFORM:-linux/amd64}
  # This is an array rather than a string because paths may contain spaces, and
  # a quoted string expanded unquoted would pass its quote characters through
  # literally.
  DOCKER_ARGS=(--platform "${DOCKER_PLATFORM}" "${DOCKER_ENV[@]}")

  # Optional upstream source cache. crosstool-ng downloads ~14 tarballs from
  # kernel.org, gnu.org and friends; any one of them being slow, rate-limited or
  # unavailable fails a multi-hour build. Point TARBALL_CACHE at a directory
  # holding those tarballs (the build/src directory of any published toolchain
  # is exactly the right set) and they are used instead of downloading. ct-ng
  # still verifies each SHA512, so a wrong or truncated file fails loudly rather
  # than silently building something else.
  #
  # Mounted rather than copied into the depot tree so the cache lives outside
  # any UE stream and one copy can serve repeated runs.
  # This script is usually run under sudo (for docker access), and sudo resets
  # the environment: an exported TARBALL_CACHE does not survive, and ~ expands
  # to /root rather than the invoking user's home. So when TARBALL_CACHE is not
  # set explicitly, fall back to a conventional location in the *invoking*
  # user's home, resolved via SUDO_USER rather than assuming /home/<user>.
  #
  # Passing it explicitly through sudo also works and takes precedence:
  #   sudo TARBALL_CACHE=/abs/path ./RunMe.sh
  if [ -z "${TARBALL_CACHE:-}" ]; then
    _cache_home="${HOME:-}"
    if [ -n "${SUDO_USER:-}" ]; then
      _sudo_home=$(getent passwd "${SUDO_USER}" | cut -d: -f6)
      [ -n "${_sudo_home}" ] && _cache_home="${_sudo_home}"
    fi
    if [ -n "${_cache_home}" ] && [ -d "${_cache_home}/ct-ng-tarballs" ]; then
      TARBALL_CACHE="${_cache_home}/ct-ng-tarballs"
      echo "Using tarball cache found at ${TARBALL_CACHE}"
    fi
  fi

  if [ -n "${TARBALL_CACHE:-}" ]; then
    if [ ! -d "${TARBALL_CACHE}" ]; then
      echo "TARBALL_CACHE is set but '${TARBALL_CACHE}' is not a directory" >&2
      exit 1
    fi
    # docker -v takes a relative source to be a named volume, not a directory.
    TARBALL_CACHE=$(cd "${TARBALL_CACHE}" && pwd)
    DOCKER_ARGS+=(-v "${TARBALL_CACHE}:/tarballs:ro")
  fi

  echo docker run -t --name ${ImageName} "${DOCKER_ARGS[@]}" -v "${SCRIPT_DIR}:/src" ${Image} /src/${SCRIPT_NAME}
  #docker run -t --name ${ImageName} "${DOCKER_ARGS[@]}" -v "${SCRIPT_DIR}:/src" ${Image} /src/${SCRIPT_NAME}

  # Use if you want a shell when a command fails in the script
  docker run -it --name ${ImageName} "${DOCKER_ARGS[@]}" -v "${SCRIPT_DIR}:/src" ${Image} bash -c "/src/${SCRIPT_NAME}; bash"

  #echo Removing ${ImageName}...
  docker rm ${ImageName}

else


  if [ $UID -eq 0 ]; then
    ##############################################################################
    # docker root commands
    ##############################################################################



  if [ "${Image}" == "centos:7" ]; then
##### CentOs 7 stuff #####
    echo "Running with Centos 7"
    sleep 5
    yum install -y epel-release centos-release-scl dnf dnf-plugins-core

    # needed for mingw due to https://pagure.io/fesco/issue/2333
    dnf -y copr enable alonid/mingw-epel7

    yum install -y ncurses-devel patch make tree zip \
        git wget which gcc-c++ gperf bison flex texinfo bzip2 help2man file unzip autoconf libtool \
        glibc-static libstdc++-devel libstdc++-static mingw64-gcc mingw64-gcc-c++ mingw64-winpthreads-static \
        devtoolset-8-gcc.x86_64 devtoolset-8-gcc-c++.x86_64 libisl-devel openssl openssl-devel python3 zlib-static

    # build a proper cmake
    pushd ${DOCKER_BUILD_DIR}
    if ! [ -f "cmake.done" ]; then
        git clone http://github.com/Kitware/CMake.git

        cd CMake
        ./bootstrap --parallel=128 && make -j128 && make install && ln -s /usr/local/bin/cmake /usr/bin/cmake3
        popd
    fi

##### End CentOs 7 stuff #####
  else
    echo "Running with Rockylinux 8"
    sleep 5
##### Rocky Linux 8 stuff #####
	dnf install -y 'dnf-command(config-manager)'
	dnf config-manager --enable powertools
	yum install -y ncurses-devel patch make cmake3 zip git wget which gcc-c++ bzip2 file unzip autoconf libtool glibc-devel libstdc++-devel xz flex bison file unzip autoconf libtool diffutils openssl openssl-devel rsync perl-libintl perl-Text-Unidecode mingw32-gcc mingw32-gcc-c++ mingw64-gcc mingw64-gcc-c++ glibc-static mingw32-winpthreads-static.noarch mingw64-winpthreads-static.noarch libstdc++-static texinfo help2man perl-Unicode-Normalize gettext python38

##### End Rocky Linux 8 stuff #####
  fi

    # Create non-privileged user and workspace
    adduser buildmaster || echo "User exists"
    mkdir -p ${DOCKER_BUILD_DIR}
    chown buildmaster:nobody -R ${DOCKER_BUILD_DIR}

    # Pass BUILD_VANILLA_LLVM across the su boundary as an explicit assignment
    # rather than relying on su's environment-preservation behaviour. Note that
    # su -m/-p would preserve it but would also keep root's HOME, which breaks
    # build_linux_toolchain.sh writing to $HOME/.wgetrc as buildmaster.
    exec su -c "BUILD_VANILLA_LLVM='${BUILD_VANILLA_LLVM:-0}' '$0'" buildmaster
  fi

  ##############################################################################
  # docker user level commands
  ##############################################################################
  cd ${DOCKER_BUILD_DIR}
  /src/build_linux_toolchain.sh

fi
