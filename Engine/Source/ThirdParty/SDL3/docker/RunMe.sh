#!/bin/bash

# Blog post for setting up arm multiarch docker images:
#   Cross Building and Running Multi-Arch Docker Images
#   https://www.ecliptik.com/Cross-Building-and-Running-Multi-Arch-Docker-Images/
#
#   this link might be more relevant for modern docker: https://www.docker.com/blog/getting-started-with-docker-for-arm-on-linux
#
# Building the aarch64 libraries on an x86_64 host needs qemu emulation registered with the kernel.
# TL;DR:
#   apt-get install qemu-user-static
#
# Do not run a binfmt-registering container such as docker/binfmt or multiarch/qemu-user-static:register:
# it replaces the host's registration with one pointing inside the removed container. To recover from that:
#
#   for f in /proc/sys/fs/binfmt_misc/qemu-*; do echo -1 | sudo tee $f >/dev/null; done
#   sudo systemctl restart systemd-binfmt
#
# To test docker images, run something like this:
#   docker run -v /epic:/epic -it --platform linux/arm64 rockylinux/rockylinux:8.4 /bin/bash

SCRIPT_DIR=$(cd "$(dirname "$BASH_SOURCE")" ; pwd)
SDL_DIR=${SCRIPT_DIR}/../SDL-gui-backend

DISTRO=${1:-Rocky8}

BuildSDL3WithDocker()
{
	local Arch=$1
	local Platform=$2
	local Image=$3
	local ImageName=temp_build_linux_sdl3
	local LibDir=${SDL_DIR}/lib/Unix/${Arch}

	# Otherwise a broken emulator surfaces as a toolchain failure part way through the build.
	local PreflightOutput
	if ! PreflightOutput=$(docker run --rm --platform ${Platform} ${Image} true 2>&1); then
		echo "${PreflightOutput}"
		echo "error: cannot run ${Platform} containers, so ${Arch} cannot be built."
		echo "       If this is an exec format error, install qemu-user-static and see the notes at the top of this script."
		exit 1
	fi

	echo Building ${Arch}...
	echo docker run -t --name ${ImageName} --platform ${Platform} -v ${SCRIPT_DIR}/../../Vulkan:/Vulkan -v ${SDL_DIR}:/SDL-gui-backend -v ${SCRIPT_DIR}:/src ${Image} /src/docker-build-sdl3.sh
	#docker run -it --name ${ImageName} --platform ${Platform} -v ${SCRIPT_DIR}/../../Vulkan:/Vulkan -v ${SDL_DIR}:/SDL-gui-backend -v ${SCRIPT_DIR}:/src ${Image} bash -c "/src/docker-build-sdl3.sh ${DISTRO} ; bash"
	docker run -it --name ${ImageName} --platform ${Platform} -v ${SCRIPT_DIR}/../../Vulkan:/Vulkan -v ${SDL_DIR}:/SDL-gui-backend -v ${SCRIPT_DIR}:/src ${Image} bash -c "/src/docker-build-sdl3.sh ${DISTRO}"
	local BuildResult=$?

	# Keep the existing libraries if the build failed.
	if [ ${BuildResult} -ne 0 ]; then
		echo "error: ${Arch} build failed (exit ${BuildResult}); leaving ${LibDir} untouched."
		docker rm ${ImageName} > /dev/null
		exit 1
	fi

	echo Copying files...
	local StagingDir
	if ! StagingDir=$(mktemp -d); then
		docker rm ${ImageName} > /dev/null
		exit 1
	fi
	local CopyResult=0
	for Lib in libSDL3_fPIC_Debug.a libSDL3.a libSDL3_fPIC.a; do
		docker cp ${ImageName}:/build/${Lib} "${StagingDir}/" || CopyResult=1
	done

	echo Cleaning up...
	if ! docker rm ${ImageName} > /dev/null; then
		echo "warning: could not remove the ${ImageName} container; remove it with 'docker rm ${ImageName}' before the next run."
	fi

	if [ ${CopyResult} -ne 0 ]; then
		echo "error: could not copy the ${Arch} libraries out of the container; leaving ${LibDir} untouched."
		rm -rf "${StagingDir}"
		exit 1
	fi

	mkdir -p "${LibDir}" || exit 1
	# Delete first: mv cannot replace the read-only libraries when they are not checked out.
	rm -rf "${LibDir}"/libSDL3*.a
	mv "${StagingDir}"/libSDL3*.a "${LibDir}/" || exit 1
	rmdir "${StagingDir}"
}

if [ ${DISTRO} == "CentOS7" ]; then
	echo Building SDL on CentOS 7
	BuildSDL3WithDocker x86_64-unknown-linux-gnu      linux/amd64    centos:7
	BuildSDL3WithDocker aarch64-unknown-linux-gnueabi linux/arm64    centos:7
elif [ ${DISTRO} == "Rocky8" ]; then
	echo Building SDL on Rocky 8.4
	BuildSDL3WithDocker x86_64-unknown-linux-gnu      linux/amd64    rockylinux/rockylinux:8.4
	BuildSDL3WithDocker aarch64-unknown-linux-gnueabi linux/arm64    rockylinux/rockylinux:8.4
else
	echo Unsupported distro: ${DISTRO}
	exit 1
fi
