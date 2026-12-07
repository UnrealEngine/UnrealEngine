#!/bin/bash

## Unreal Engine 4 Build script for SDL3
## Copyright Epic Games, Inc. All Rights Reserved.

# Should be run in docker image, launched something like this (see RunMe.sh script):
#   docker run --name ${ImageName} --platform linux/arm64 -v ${SCRIPT_DIR}/../../Vulkan:/Vulkan -v ${SDL_DIR}:/SDL-gui-backend -v ${SCRIPT_DIR}:/src ${Image} /src/docker-build-sdl2.sh
#
# Expects these mapped directories:
#   /Vulkan: vulkan sdk
#   /SDL-gui-backend: SDL3 source
#
# Built libSDL libraries are in /build directory

DISTRO=${1:-Rocky8}

if [ $UID -eq 0 ]; then

	if [ ${DISTRO} == "CentOS7" ]; then
		# Centos 7

		# first we need to fix up the yum repos since CentOS 7 is EOL and mirrorlist.centos.org is now offline
		sed -i s/mirror.centos.org/vault.centos.org/g /etc/yum.repos.d/*.repo
		sed -i s/^#.*baseurl=http/baseurl=http/g /etc/yum.repos.d/*.repo
		sed -i s/^mirrorlist=http/#mirrorlist=http/g /etc/yum.repos.d/*.repo

		# now install stuff
		yum install -y epel-release || exit 1
		yum install -y cmake3 make gcc-c++ || exit 1
		yum install -y libXcursor-devel libXinerama-devel libxi-dev libXrandr-devel libXScrnSaver-devel libXi-devel libXtst-devel mesa-libGL-devel mesa-libEGL-devel pulseaudio-libs-devel wayland-protocols-devel wayland-devel libxkbcommon-devel mesa-libwayland-egl-devel alsa-lib-devel libudev-devel || exit 1
	elif [ ${DISTRO} == "Rocky8" ]; then
		yum install -y epel-release || exit 1
		yum install -y gcc gcc-c++ git-core make cmake \
			alsa-lib-devel pulseaudio-libs-devel libX11-devel \
			libXext-devel libXrandr-devel libXcursor-devel libXfixes-devel \
			libXi-devel libXScrnSaver-devel libXtst-devel dbus-devel systemd-devel \
			mesa-libGL-devel libxkbcommon-devel mesa-libGLES-devel \
			mesa-libEGL-devel vulkan-devel wayland-devel wayland-protocols-devel libdrm-devel \
			python39 python39-pip || exit 1

		# SDL only enables its PipeWire backend against libpipewire-0.3 >= 0.3.44, and Rocky 8 ships 0.3.6,
		# so without this the backend is silently left out and SDL falls back to PulseAudio. SDL dlopens
		# libpipewire at runtime, so this build is only used for its headers and library name; nothing from
		# it is linked into or shipped with SDL. Most features are disabled to keep the dependencies to the
		# packages above.
		PipeWireVersion=1.0.5
		PipeWireSha256=c5a5de26d684a1a84060ad7b6131654fb2835e03fccad85059be92f8e3ffe993
		python3.9 -m pip install 'meson==1.4.1' 'ninja==1.11.1.1' || exit 1
		mkdir -p /pipewire-src || exit 1
		pushd /pipewire-src
		curl -sSfL -o pipewire-${PipeWireVersion}.tar.gz https://gitlab.freedesktop.org/pipewire/pipewire/-/archive/${PipeWireVersion}/pipewire-${PipeWireVersion}.tar.gz || exit 1
		echo "${PipeWireSha256}  pipewire-${PipeWireVersion}.tar.gz" | sha256sum -c - || exit 1
		tar xzf pipewire-${PipeWireVersion}.tar.gz || exit 1
		cd pipewire-${PipeWireVersion}
		meson setup build --prefix=/opt/pipewire --libdir=lib64 --buildtype=release \
			-Dauto_features=disabled -Dsession-managers='[]' -Dexamples=disabled -Dtests=disabled \
			-Dpipewire-alsa=disabled -Dpipewire-jack=disabled -Dpipewire-v4l2=disabled -Ddocs=disabled -Dman=disabled \
			-Dflatpak=disabled -Dsystemd-user-service=disabled -Dlegacy-rtkit=false || exit 1
		ninja -C build install || exit 1
		popd

	else
		echo Unsupported distro ${DISTRO}
		exit 1
	fi

	# Create non-privileged user and workspace
	adduser buildmaster
	mkdir -p /build
	chown buildmaster:nobody -R /build
	cd /build

	exec su buildmaster "$0"
fi

# This will be run from user buildmaster

export VULKAN_SDK=/Vulkan
export SDL_DIR=/SDL-gui-backend

# PipeWire built above for the Rocky 8 image.
if [ -d /opt/pipewire/lib64/pkgconfig ]; then
	export PKG_CONFIG_PATH=/opt/pipewire/lib64/pkgconfig${PKG_CONFIG_PATH:+:${PKG_CONFIG_PATH}}
fi

export ARCH=$(uname -m)

# Get num of cores
export CORES=$(getconf _NPROCESSORS_ONLN)
echo Using ${CORES} cores for building

BuildWithOptions()
{
	local BuildDir=$1
	local StaticLibName=$2
	local SdlLibName=$3
	local SdlDir=$4
	local Cflags="$5"
	shift 5
	local Options="$@"

	rm -rf $BuildDir
	mkdir -p $BuildDir
	pushd $BuildDir

	# Building with OGL breaks SDL_CreateWindow() on embedded devices w/o proper GL libraries
	#   http://lists.libsdl.org/pipermail/commits-libsdl.org/2017-September/001967.html
	if [[ ${ARCH} == 'aarch64' ]]; then
		Options+=' -DSDL_VIDEO_OPENGL=OFF'
	fi

	# first build SDL3 lib
	set -x
	cmake3 $Options -DCMAKE_C_FLAGS="${Cflags}" $SdlDir || exit 1
	set +x

	# A missing or too old dependency silently drops an SDL backend, so make sure the PipeWire audio backend
	# made it in and is loaded at runtime rather than linked.
	# Match only a real #define: CMake writes a disabled option as a "/* #undef ... */" comment.
	if [ -d /opt/pipewire ] && ! grep -qsE "^#define SDL_AUDIO_DRIVER_PIPEWIRE_DYNAMIC " include-config-*/build_config/SDL_build_config.h; then
		echo "error: SDL was configured without its dynamically loaded PipeWire audio backend."
		exit 1
	fi

	make -j${CORES} || exit 1

	mv $StaticLibName ../$SdlLibName || exit 1
	popd
}

set -e

OPTS=()
OPTS+=(-DSDL_STATIC=ON)
OPTS+=(-DSDL_SHARED=OFF)
OPTS+=(-DSDL_KMSDRM=OFF)

# build Debug with -fPIC so it's usable in any type of build
BuildWithOptions Debug            libSDL3.a  libSDL3_fPIC_Debug.a ${SDL_DIR}      "-gdwarf-4 -fPIC"  -DCMAKE_BUILD_TYPE=Debug   -DSDL_STATIC_PIC=ON    "${OPTS[@]}"
BuildWithOptions Release          libSDL3.a  libSDL3.a            ${SDL_DIR}      "-gdwarf-4"        -DCMAKE_BUILD_TYPE=Release                        "${OPTS[@]}"
BuildWithOptions ReleasePIC       libSDL3.a  libSDL3_fPIC.a       ${SDL_DIR}      "-gdwarf-4 -fPIC"  -DCMAKE_BUILD_TYPE=Release -DSDL_STATIC_PIC=ON    "${OPTS[@]}" 

set +e
