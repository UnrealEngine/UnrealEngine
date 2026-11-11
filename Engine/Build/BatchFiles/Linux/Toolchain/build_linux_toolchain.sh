#!/bin/bash

set -x
set -eu

ToolChainVersion=v26

# This script produces the sysroots, and EpicClang's build.go produces the
# compiler. BUILD_VANILLA_LLVM=1 additionally builds a vanilla clang, as a
# fallback for an emergency rollback or for the experimental Mac toolchain.
BUILD_VANILLA_LLVM=${BUILD_VANILLA_LLVM:-0}

# The authoritative LLVM version is allLLVMVersions in build.go. The LLVM_*
# variables below are used only by the BUILD_VANILLA_LLVM path.
LLVM_VERSION_MAJOR=20
LLVM_VERSION=${LLVM_VERSION_MAJOR}.1.8
LLVM_BRANCH=release/${LLVM_VERSION_MAJOR}.x
LLVM_TAG=llvmorg-${LLVM_VERSION}

LLVM_URL=https://github.com/llvm/llvm-project/releases/download/llvmorg-${LLVM_VERSION}
ZLIB_PATH=/src/1.3

ToolChainVersionName="${ToolChainVersion}_clang-${LLVM_VERSION}-rockylinux8"

TARGETS="x86_64-unknown-linux-gnu aarch64-unknown-linux-gnueabi"

OutputDirLinux=/src/build/OUTPUT-linux
OutputDirWindows=/src/build/OUTPUT-windows
InstallClangDir=/src/build/install-clang

# crosstool-ng's local tarball cache, which must match CT_LOCAL_TARBALLS_DIR in
# every *.config. It lives under the mounted /src/build rather than in the
# container's home so it survives as long as the ct-ng-build stamps that assume
# it, since every run starts a fresh container.
CtTarballsDir=/src/build/tarballs

# The sysroot is a standalone artifact identified solely by its distro tag: it
# is tied to the distro and version, changes only when minspec OS changes, and
# there is never more than one per tag. Consumers find it via the matching
# "-rockylinux8" suffix.
SysrootName=rockylinux8
SysrootStageDir=/src/build/sysroot-stage

DirsToDelete=

# Default permissions
umask 0022

# Get num of cores
CORES=$(getconf _NPROCESSORS_ONLN)
echo Using $CORES cores for building

echo "check_certificate=off" > "$HOME/.wgetrc"

# Seed crosstool-ng's local tarball cache if one was mounted (see TARBALL_CACHE
# in RunMe.sh). ct-ng looks in CtTarballsDir before downloading, and saves
# whatever it downloads there. It verifies every tarball's SHA512, so a stale or
# truncated file fails the digest check rather than being used silently.
mkdir -p "$CtTarballsDir"
if [ -d /tarballs ]; then
	# The copy below ignores errors, so an unreadable mount would otherwise go
	# unnoticed until a download fails.
	if [ ! -r /tarballs ] || [ ! -x /tarballs ]; then
		echo "ERROR: $(id -un) cannot read the mounted tarball cache. Make TARBALL_CACHE readable by all users." >&2
		exit 1
	fi
	echo "Seeding tarball cache from /tarballs..."
	cp -n /tarballs/* "$CtTarballsDir/" 2>/dev/null || true
	# The mount is read-only and its files are likely mode 444. cp derives the
	# destination mode from the source, and ct-ng symlinks these into its own
	# tarballs dir, so without this the packaging step below inherits read-only
	# files and its second copy (the two targets share upstream tarballs) fails
	# with "cannot create regular file: Permission denied". Match what a
	# downloaded tarball would look like instead.
	chmod 644 "$CtTarballsDir"/* 2>/dev/null || true
	ls "$CtTarballsDir" | sed 's/^/  cached: /'
fi

# Copy the source tarballs a ct-ng build used into dst, as the provenance record.
#
# ct-ng records the tarballs a build used as links in its .build/tarballs
# directory, so walking those links copies exactly what that config needed and
# nothing else the cache holds. Each link is resolved by name against
# CtTarballsDir, which also covers links left by a run whose cache lived in a
# container home that no longer exists.
copy_ct_tarballs() {
	local src="$1" dst="$2" t name found=0
	for t in "$src"/*; do
		[ -e "$t" ] || [ -L "$t" ] || continue
		found=1
		name=$(basename "$t")
		if [ -e "$t" ]; then
			cp -f -L "$t" "$dst/"
		elif [ -f "$CtTarballsDir/$name" ]; then
			cp -f "$CtTarballsDir/$name" "$dst/"
		else
			echo "ERROR: tarball '$name' used by $src is missing from $CtTarballsDir." >&2
			echo "       Mount the tarball cache (TARBALL_CACHE in RunMe.sh), or delete" >&2
			echo "       /src/build/ct-ng-build*.done so crosstool-ng downloads it again." >&2
			return 1
		fi
	done
	if [ "$found" = "0" ]; then
		echo "ERROR: $src records no tarballs" >&2
		return 1
	fi
}

if [ ! -f "/src/build/crosstool-ng.clone.done" ] || [ ! -d crosstool-ng ]; then
	# A crosstool-ng directory without the sentinel is an interrupted clone, or
	# one made by a run that predates the sentinel. git refuses to clone into a
	# non-empty directory, so start from scratch. A sentinel without the
	# directory means the checkout was deleted.
	rm -rf crosstool-ng
	git clone http://github.com/crosstool-ng/crosstool-ng -b crosstool-ng-1.26.0
	touch /src/build/crosstool-ng.clone.done
fi

# Build crosstool-ng. The clone above is guarded by a sentinel but this was not,
# so every re-run paid for autoreconf + configure + make again even when nothing
# had changed. Gate on the built artifact rather than a sentinel file: with
# --enable-local ct-ng runs from the source directory, so ./ct-ng existing *is*
# the proof it was built, and the check self-heals if the tree is wiped without
# the sentinels going with it.
if [ ! -x crosstool-ng/ct-ng ]; then
	pushd crosstool-ng
	./bootstrap && ./configure --enable-local && make
	popd
fi

# Build linux toolchain to OUTPUT-linux.
#
# The configs set CT_RM_RF_PREFIX_DIR, so a rebuild replaces the reshaped
# prefix with crosstool-ng's raw output. Each rebuild therefore clears the
# stamps of the steps that reshape and package that output.
for arch in $TARGETS; do
	if [ ! -f "/src/build/ct-ng-build.$arch.done" ]; then
		rm -f copy-linux-toolchain-vanilla*.done emit-sysroot.done build-runtime.done
		rm -rf build-linux-$arch
		mkdir -p build-linux-$arch
		pushd build-linux-$arch
		cp -f /src/$arch.linux.config .config
		../crosstool-ng/ct-ng build.$CORES
		popd
		touch /src/build/ct-ng-build.$arch.done
	fi
done

# Build windows toolchain to OUTPUT-windows.
#
# These canadian-cross runs are NOT optional. They produce the Windows-hosted
# GNU cross tools (<triple>-ranlib, -as, -nm, -objcopy, -objdump, -ar), which
# Engine/Source/ThirdParty/CMake/PlatformScripts/Unix/Unix.cmake resolves from
# ${CMAKE_SYSROOT}/bin with a .exe suffix on WIN32. That is the main path by
# which non-Linux developers cross-compile glibc-compliant third-party
# libraries for Linux from a Windows host, so dropping these runs would break
# BuildCMakeLib.
for arch in $TARGETS; do
	if [ ! -f "/src/build/ct-ng-build-windows.$arch.done" ]; then
		rm -f copy-windows-toolchain.done emit-sysroot.done
		rm -rf build-windows-$arch
		mkdir -p build-windows-$arch
		pushd build-windows-$arch
		cp -f /src/$arch.windows.config .config
		../crosstool-ng/ct-ng build.$CORES
		popd
		touch /src/build/ct-ng-build-windows.$arch.done
	fi
done

# since we are -u in the bash script and this ENV is not set it complains when source the devtoolset-7
export MANPATH=""

# need to unset this or crosstools complains
unset LD_LIBRARY_PATH

#
# Linux
#

if [ "$BUILD_VANILLA_LLVM" = "1" ]; then

echo "Cloning LLVM (tag $LLVM_TAG only)"
# clone -b can also accept tag names
if ! [ -d llvm-src ]; then
	git clone https://github.com/llvm/llvm-project llvm-src -b ${LLVM_TAG} --single-branch --depth 1 -c advice.detachedHead=false
	pushd llvm-src
	git -c advice.detachedHead=false checkout tags/${LLVM_TAG} -b ${LLVM_BRANCH}
	popd
fi


# Leaving these for now in case testing reveals that one or more of them are still needed
# this fixes an issue where AT_HWCAP2 is just not defined correctly in our sysroot. This is likely due to
# AT_HWCAP2 being around since glibc 2.18 offically, while we are still stuck on 2.17 glibc.
#patch -d llvm-src -p 1 < /src/patches/compiler-rt/manually-define-AT_HWCAP2.diff

# this fixes lack of HWCAP_CRC32 in the old glibc (similar issue)
#patch -d llvm-src -p 1 < /src/patches/compiler-rt/cpu_model_define_HWCAP_CRC32.diff

# move back to defaulting to dwarf 4, as if we leave to dwarf 5 libs built with dwarf5 will force everything to dwarf5
# even if you request dwarf 4. dwarf 5 currently causes issues with dump_syms and gdb/lldb earlier versions
#patch -d llvm-src -p 1 < /src/patches/clang/default-dwarf-4.patch

# add a patch to disable auto-upgrade of debug info. It missed clang 16.x, so this patch shouldn't be needed for clang 17.x going forward
# See https://reviews.llvm.org/D143229 for context
#patch -d llvm-src -p 1 < /src/patches/llvm/disable-auto-upgrade-debug-info.patch

# LLVM has just failed to support stand-alone LLD build, cheat by moving a required header into a location it can be found easily
# if you fulling include this you end up breaking other things. https://github.com/llvm/llvm-project/issues/48572
#cp -rf llvm-src/libunwind/include/mach-o/ llvm-src/llvm/include

if [ ! -f build-clang.done ]; then
	mkdir -p build-clang
	pushd build-clang
		# CMake Error at cmake/modules/CheckCompilerVersion.cmake:40 (message):
		#   Host GCC version should be at least 5.1 because LLVM will soon use new C++
		#   features which your toolchain version doesn't support.  Your version is
		#   4.8.5.  You can temporarily opt out using
		#   LLVM_TEMPORARILY_ALLOW_OLD_TOOLCHAIN, but very soon your toolchain won't be
		#   supported.

		# libunwind in LLVM_ENABLE_RUNTIMES is mutually exclusive with -DLIBCXXABI_USE_LLVM_UNWINDER=OFF
		cmake3 -G "Unix Makefiles" -S ../llvm-src/llvm -B .  \
			-DLLVM_ENABLE_PROJECTS="llvm;clang;lld;compiler-rt" \
			-DLLVM_ENABLE_RUNTIMES="libcxx;libcxxabi" \
			-DLIBCXXABI_USE_LLVM_UNWINDER=OFF \
			-DLIBCXX_ENABLE_SHARED=OFF \
			-DLIBCXXABI_ENABLE_SHARED=OFF \
			-DCMAKE_BUILD_TYPE=Release \
			-DLLVM_ENABLE_TERMINFO=OFF \
			-DLLVM_ENABLE_LIBXML2=OFF \
			-DLLVM_ENABLE_ZLIB=FORCE_ON \
			-DZLIB_LIBRARY="$ZLIB_PATH/lib/Unix/x86_64-unknown-linux-gnu/Release/libz.a" \
			-DZLIB_INCLUDE_DIR="$ZLIB_PATH/include" \
			-DLLVM_ENABLE_LIBCXX=1 \
			-DCMAKE_INSTALL_PREFIX=${InstallClangDir} \
			-DLLVM_INCLUDE_BENCHMARKS=OFF \
			-DLLVM_TARGETS_TO_BUILD="AArch64;X86" \
			-DCLANG_REPOSITORY_STRING="github.com/llvm/llvm-project" \
	
		make -j$CORES && make install
	popd
	touch build-clang.done
fi

fi # BUILD_VANILLA_LLVM


# Copy files. The stamp names the mode, because a vanilla run copies clang on
# top of what a sysroot-only run copies, and must not be skipped by the stamp
# a sysroot-only run left behind.
if [ ! -f copy-linux-toolchain-vanilla${BUILD_VANILLA_LLVM}.done ]; then
	for arch in $TARGETS; do
		echo "Copying ${arch} toolchain..."

		pushd ${OutputDirLinux}/$arch/
			chmod -R +w .

			if [ -d "$arch" ]; then
				# copy $arch/include/c++ to include/c++
				cp -r -L $arch/include .

				# copy usr lib64 and include dirs
				mkdir -p usr
				cp -r -L $arch/sysroot/usr/include usr
				cp -r -L $arch/sysroot/usr/lib64 usr
				cp -r -L $arch/sysroot/usr/lib usr

				cp -r -L $arch/sysroot/lib64 .
				cp -r -L $arch/sysroot/lib .

				[[ -f build.log.bz2 ]] && mv build.log.bz2 ../../build-linux-$arch.log.bz2

				# don't remove for now so that I can update the copy operations
				if [ ! -f /src/debug_flow_on ]; then
					DirsToDelete="${DirsToDelete} ${PWD}/$arch"
				fi
			fi
		popd

		if [ "$BUILD_VANILLA_LLVM" = "1" ]; then
		echo "Copying clang..."
		cp -L ${InstallClangDir}/bin/clang           ${OutputDirLinux}/$arch/bin/
		cp -L ${InstallClangDir}/bin/clang++         ${OutputDirLinux}/$arch/bin/
		cp -L ${InstallClangDir}/bin/lld             ${OutputDirLinux}/$arch/bin/
		cp -L ${InstallClangDir}/bin/ld.lld          ${OutputDirLinux}/$arch/bin/
		cp -L ${InstallClangDir}/bin/llvm-ar         ${OutputDirLinux}/$arch/bin/
		cp -L ${InstallClangDir}/bin/llvm-ranlib     ${OutputDirLinux}/$arch/bin/
		cp -L ${InstallClangDir}/bin/llvm-profdata   ${OutputDirLinux}/$arch/bin/
		cp -L ${InstallClangDir}/bin/llvm-objcopy    ${OutputDirLinux}/$arch/bin/
		cp -L ${InstallClangDir}/bin/llvm-symbolizer ${OutputDirLinux}/$arch/bin/
		cp -L ${InstallClangDir}/bin/llvm-cov        ${OutputDirLinux}/$arch/bin/

		if [ "$arch" == "x86_64-unknown-linux-gnu" ]; then
			cp -r -L ${InstallClangDir}/lib/clang ${OutputDirLinux}/$arch/lib/

			# copy libc++.a and friends to lib64.  This will need to move out to where the libc++ stuff currently lives in the tree
			cp -L ${InstallClangDir}/lib/$arch/* ${OutputDirLinux}/$arch/lib64
			# __config_site ends up in a different dir for x86_64, make sure to grab it and the regular includes
			cp -r -L ${InstallClangDir}/include/$arch/c++/v1 ${OutputDirLinux}/$arch/include/c++
			cp -r -L ${InstallClangDir}/include/c++/v1 ${OutputDirLinux}/$arch/include/c++
		fi
		fi # BUILD_VANILLA_LLVM
	done
	touch copy-linux-toolchain-vanilla${BUILD_VANILLA_LLVM}.done
fi

#
# Windows
#
# The canadian runs populate OUTPUT-windows with ct-ng's raw <triple>/sysroot/...
# nesting. This block reshapes each target tree into the same sysroot layout the
# Linux block produces above, so the emit step below finds the same shape under
# both hosts. The vanilla compiler-rt, libc++ and llvm-symbolizer reach this tree
# later, in the Windows packing step, because the aarch64 copies do not exist
# until the runtime build below has run.
if [ ! -f copy-windows-toolchain.done ]; then
	for arch in $TARGETS; do
		echo "Copying Windows $arch toolchain..."

		pushd ${OutputDirWindows}/$arch/
			chmod -R +w .

			if [ -d "$arch" ]; then
				# copy $arch/include/c++ to include/c++
				cp -r -L $arch/include .

				# copy usr lib64 and include dirs
				mkdir -p usr
				cp -r -L $arch/sysroot/usr/include usr
				cp -r -L $arch/sysroot/usr/lib64 usr
				cp -r -L $arch/sysroot/usr/lib usr

				cp -r -L $arch/sysroot/lib64 .
				cp -r -L $arch/sysroot/lib .

				[[ -f build.log.bz2 ]] && mv build.log.bz2 ../../build-windows-$arch.log.bz2

				if [ ! -f /src/debug_flow_on ]; then
					DirsToDelete="${DirsToDelete} ${PWD}/$arch"
				fi
			fi
		popd
	done
	touch copy-windows-toolchain.done
fi

# Emit the standalone sysroot artifact. A BUILD_VANILLA_LLVM=1 run skips this
# step entirely and produces the vanilla outputs alone. The archives are checked
# as well as the stamp, so moving one into the sysroot store re-emits it.
if [ "$BUILD_VANILLA_LLVM" != "1" ] && { [ ! -f emit-sysroot.done ] ||
	[ ! -f /src/build/sysroot-${SysrootName}-HostLinux.zip ] ||
	[ ! -f /src/build/sysroot-${SysrootName}-HostWin64.zip ]; }; then
	# Cleared first, so a run interrupted part way through leaves no stamp
	# vouching for a partial archive.
	rm -f emit-sysroot.done

	# crosstool-ng leaves broken symlinks in its output, notably
	# lib/bfd-plugins/liblto_plugin, which points at a liblto_plugin that does
	# not exist under libexec. The copies below use cp -L, which dereferences
	# symlinks and therefore fails on a broken one. The packing step further
	# down removes these for the same reason (see the "remove broken links
	# before tar" find), but it runs much later, so they are removed here as
	# well. Deleting a broken link can only ever remove something that could
	# not be dereferenced anyway.
	find ${OutputDirLinux} ${OutputDirWindows} -xtype l -delete

	rm -rf ${SysrootStageDir}
	# One tree is emitted per host, because the sysroot content is
	# host-independent while the bin/ tools are not. The names are HostLinux
	# and HostWin64 rather than linux and windows, matching how
	# //Depot/CarefullyRedist separates hosts.
	for host in HostLinux HostWin64; do
		case $host in
			HostLinux) src_root=${OutputDirLinux} ;;
			HostWin64) src_root=${OutputDirWindows} ;;
		esac

		for arch in $TARGETS; do
			echo "Emitting ${host} sysroot for ${arch}..."
			dest=${SysrootStageDir}/${SysrootName}/$host/$arch
			mkdir -p $dest

			pushd ${src_root}/$arch/
				# bin/ and libexec/ are included because Unix.cmake resolves
				# the host-specific GNU cross tools (<triple>-ranlib, -as, -nm,
				# -objcopy, -objdump) from bin/, with a .exe suffix on Windows
				# hosts. They are not vestigial.
				for d in bin libexec usr etc share include lib lib64; do
					[ -d "$d" ] && cp -r -L "$d" "$dest/"
				done
			popd

			# Drop anything the compiler owns; keep lib/gcc and
			# include/c++/8.5.0, which clang's driver needs for crtbegin.o,
			# libgcc.a and libstdc++. crosstool-ng puts only <triple>-* tools
			# in bin/, so anything else there is a vanilla clang left by an
			# earlier BUILD_VANILLA_LLVM=1 run in this build directory.
			if [ -d $dest/bin ]; then
				find $dest/bin -maxdepth 1 ! -type d ! -name "${arch}-*" -delete
			fi
			rm -rf $dest/lib/clang
			rm -rf $dest/include/c++/v1
			rm -f  $dest/lib64/libc++*

			# On x86_64 the loose files in lib/ are byte-identical duplicates
			# of those in lib64/. The Linux-hosted package omits them, because
			# the native toolchain's own ELF binaries would otherwise resolve
			# the target glibc out of lib/ at runtime and crash.
			#
			# HostWin64 keeps them deliberately. Windows host binaries cannot
			# load a Linux .so, so that crash cannot happen there. The
			# duplicates cost around 140MB, but this step preserves the shape
			# of the package, so anything resolving -L<sysroot>/lib on a
			# Windows host keeps working.
			#
			# Directories (gcc/, bfd-plugins/) are load-bearing for clang's
			# driver and are kept on both hosts.
			if [ "$host" = "HostLinux" ] && [ "$arch" = "x86_64-unknown-linux-gnu" ]; then
				find $dest/lib -maxdepth 1 -type f -delete
			fi
		done
	done

	# Provenance travels with the sysroot rather than with the compiler, because
	# the sysroot is what it describes. It records the upstream sources these
	# sysroots are built from and the scripts that build them. EpicClang stages
	# it into each toolchain bundle it assembles, which is how licensees receive
	# the build/ directory.
	#
	# It is assembled here, inside the emit step, so that it exists before the
	# zips are written. The packing step further down builds an equivalent
	# build/ of its own for the .tar.gz. That duplication is deliberate, because
	# reordering the packing step to share this one would move work that the
	# BUILD_VANILLA_LLVM path also runs.
	#
	# The tarball set is seeded from the linux ct-ng directories alone. Both
	# hosts fetch the same upstream archives with identical checksums, verified
	# by md5 across build-linux-* and build-windows-*, and the canadian configs
	# differ in host settings rather than in source versions. -f is needed
	# because the two targets share those tarballs, so the second copy
	# overwrites the first.
	#
	# There is no LLVM source snapshot, because the compiler comes from
	# EpicClang, whose full source of upstream plus Epic's patches reaches
	# licensees through Perforce.
	SysrootBuildDir=${SysrootStageDir}/${SysrootName}/build
	mkdir -p ${SysrootBuildDir}/{src,scripts}
	copy_ct_tarballs /src/build/build-linux-x86_64-unknown-linux-gnu/.build/tarballs ${SysrootBuildDir}/src
	copy_ct_tarballs /src/build/build-linux-aarch64-unknown-linux-gnueabi/.build/tarballs ${SysrootBuildDir}/src
	cp -f /src/*.{config,sh,nsi,bat} ${SysrootBuildDir}/scripts

	# One archive per host, so a consumer fetches only what it needs. build/ is
	# included in both: it is ~225MB of already-compressed tarballs duplicated
	# across the two, which is the price of either host's archive being complete
	# on its own.
	pushd ${SysrootStageDir}/${SysrootName}
		for host in HostLinux HostWin64; do
			echo "Zipping ${host} sysroot..."
			rm -f /src/build/sysroot-${SysrootName}-${host}.zip
			zip -r -y -q /src/build/sysroot-${SysrootName}-${host}.zip $host build
		done
	popd

	touch emit-sysroot.done
fi

# Build compiler-rt
if [ "$BUILD_VANILLA_LLVM" = "1" ]; then
if [ ! -f build-runtime.done ]; then
for arch in $TARGETS; do
	if [ "$arch" == "x86_64-unknown-linux-gnu" ]; then
		# We already built it with clang
		continue
	fi

	mkdir -p ${OutputDirLinux}/$arch/lib/clang/${LLVM_VERSION_MAJOR}/{lib,share,include}

	# copy share + include files (same as x86_64)
	cp -r ${OutputDirLinux}/x86_64-unknown-linux-gnu/lib/clang/${LLVM_VERSION_MAJOR}/share/* ${OutputDirLinux}/$arch/lib/clang/${LLVM_VERSION_MAJOR}/share/
	cp -r ${OutputDirLinux}/x86_64-unknown-linux-gnu/lib/clang/${LLVM_VERSION_MAJOR}/include/* ${OutputDirLinux}/$arch/lib/clang/${LLVM_VERSION_MAJOR}/include/

	mkdir -p build-rt-$arch
	pushd build-rt-$arch

		cmake3 -G "Unix Makefiles" ../llvm-src/compiler-rt \
			-DCMAKE_BUILD_TYPE=Release \
			-DCMAKE_SYSTEM_NAME="Linux" \
			-DCOMPILER_RT_DEFAULT_TARGET_ONLY=ON \
			-DCMAKE_C_COMPILER_TARGET="$arch" \
			-DCMAKE_C_COMPILER=${InstallClangDir}/bin/clang \
			-DCMAKE_CXX_COMPILER=${InstallClangDir}/bin/clang++ \
			-DCMAKE_LD=${InstallClangDir}/bin/lld \
			-DCMAKE_AR=${InstallClangDir}/bin/llvm-ar \
			-DCMAKE_NM=${InstallClangDir}/bin/llvm-nm \
			-DCMAKE_RANLIB=${InstallClangDir}/bin/llvm-ranlib \
			-DLLVM_ENABLE_ZLIB=FORCE_ON \
			-DZLIB_LIBRARY="$ZLIB_PATH/lib/Unix/x86_64-unknown-linux-gnu/Release/libz.a" \
			-DZLIB_INCLUDE_DIR="$ZLIB_PATH/include" \
			-DCMAKE_EXE_LINKER_FLAGS="--target=$arch -L${OutputDirLinux}/$arch/lib64 --sysroot=${OutputDirLinux}/$arch -fuse-ld=lld" \
			-DCMAKE_C_FLAGS="--target=$arch --sysroot=${OutputDirLinux}/$arch" \
			-DCMAKE_CXX_FLAGS="--target=$arch --sysroot=${OutputDirLinux}/$arch" \
			-DCMAKE_ASM_FLAGS="--target=$arch --sysroot=${OutputDirLinux}/$arch" \
			-DCOMPILER_RT_BUILD_ORC=OFF \
			-DCOMPILER_RT_BUILD_LIBFUZZER=OFF \
			-DCMAKE_INSTALL_PREFIX=../install-rt-$arch \
			-DSANITIZER_COMMON_LINK_FLAGS="-fuse-ld=lld" \
			-DSCUDO_LINK_FLAGS="-fuse-ld=lld" \
			-DLLVM_LIBC_INCLUDE_SCUDO=ON \
			-DCOMPILER_RT_BUILD_XRAY=OFF \
			-DLLVM_CONFIG_PATH=${InstallClangDir}/bin/llvm-config \

		make -j$CORES && make install

	popd

	echo "Copying compiler rt..."
	cp -r install-rt-$arch/lib/* ${OutputDirLinux}/$arch/lib/clang/${LLVM_VERSION_MAJOR}/lib/


	echo "Building libc++..."
	mkdir -p build-libc++-$arch
	pushd build-libc++-$arch

                cmake3 -G "Unix Makefiles" ../llvm-src/runtimes \
                        -DLLVM_ENABLE_RUNTIMES="libcxx;libcxxabi" \
                        -DLIBCXXABI_USE_LLVM_UNWINDER=OFF \
                        -DLIBCXX_ENABLE_SHARED=OFF \
                        -DLIBCXXABI_ENABLE_SHARED=OFF \
                        -DCMAKE_BUILD_TYPE=Release \
                        -DCMAKE_SYSTEM_NAME="Linux" \
                        -DCMAKE_C_COMPILER_TARGET="$arch" \
                        -DCMAKE_C_COMPILER=${InstallClangDir}/bin/clang \
                        -DCMAKE_CXX_COMPILER_TARGET="$arch" \
                        -DCMAKE_CXX_COMPILER=${InstallClangDir}/bin/clang++ \
                        -DCMAKE_AR=${InstallClangDir}/bin/llvm-ar \
                        -DCMAKE_NM=${InstallClangDir}/bin/llvm-nm \
                        -DCMAKE_RANLIB=${InstallClangDir}/bin/llvm-ranlib \
                        -DCMAKE_EXE_LINKER_FLAGS="-fPIC --target=$arch -L${OutputDirLinux}/$arch/lib64 --sysroot=${OutputDirLinux}/$arch -fuse-ld=lld" \
                        -DCMAKE_C_FLAGS="-fPIC --target=$arch --sysroot=${OutputDirLinux}/$arch" \
                        -DCMAKE_CXX_FLAGS="-fPIC --target=$arch --sysroot=${OutputDirLinux}/$arch" \
                        -DCMAKE_ASM_FLAGS="-fPIC --target=$arch --sysroot=${OutputDirLinux}/$arch" \
                        -DCMAKE_INSTALL_PREFIX=../install-libc++-$arch

		make -j$CORES && make install

	echo "Copying libc++ for ${arch}..."
	cp -L ../install-libc++-${arch}/lib/* ${OutputDirLinux}/$arch/lib64
	cp -r -L ../install-libc++-${arch}/include/c++/v1 ${OutputDirLinux}/$arch/include/c++

	popd

done

touch build-runtime.done
fi
fi # BUILD_VANILLA_LLVM


# Create version file
echo "${ToolChainVersionName}" > ${OutputDirLinux}/ToolchainVersion.txt

# clean up toolchain remnants before packaging
if [ ! -f /src/debug_flow_on ]; then
	echo "Cleaning up..." 
	for dir in $DirsToDelete; do
			echo "   Removing $dir..."
			rm -rf $dir
	done    
else
	echo "Skipping cleanup because 'debug_flow_on' exists..."
fi

# Pack Linux files
pushd ${OutputDirLinux}
	mkdir -p build/{src,scripts}
	# -f is needed because both targets share the same upstream tarballs, so the
	# second copy overwrites what the first wrote. The Windows packing block
	# below uses -f for the same reason.
	#
	# This build/src is seeded from the *linux* ct-ng tarball directories and is
	# then copied into every host's sysroot package. That is safe because the
	# two hosts' tarball sets are the same 13 upstream archives with identical
	# checksums, the canadian configs differing in host settings rather than in
	# which sources they fetch. This is verified by md5 across build-linux-* and
	# build-windows-*. If the configs ever diverge on source versions, this
	# needs to become per-host again.
	copy_ct_tarballs /src/build/build-linux-x86_64-unknown-linux-gnu/.build/tarballs build/src
	copy_ct_tarballs /src/build/build-linux-aarch64-unknown-linux-gnueabi/.build/tarballs build/src
	if [ "$BUILD_VANILLA_LLVM" = "1" ]; then
		tar czfvh /src/build/llvm-${LLVM_VERSION}-github-snapshot.src.tar.gz --hard-dereference /src/build/llvm-src
		cp /src/build/*.src.tar.gz build/src
	fi
	cp -f /src/*.{config,sh,nsi,bat} build/scripts

	if [ "$BUILD_VANILLA_LLVM" = "1" ]; then
		##########################################################################
		# Full native Linux toolchain, meaning the sysroots plus a vanilla
		# clang, named by the established convention
		# vNN_clang-X.Y.Z-rockylinux8.
		##########################################################################

		# copy the toolchain in the directory named its version as per convention
		mkdir -p ${OutputDirLinux}/${ToolChainVersionName}
		cp -rf x86_64-unknown-linux-gnu ${OutputDirLinux}/${ToolChainVersionName}
		cp -rf build ${OutputDirLinux}/${ToolChainVersionName}
		cp -rf aarch64-unknown-linux-gnueabi ${OutputDirLinux}/${ToolChainVersionName}
		cp -rf ToolchainVersion.txt ${OutputDirLinux}/${ToolChainVersionName}

		# delete libraries in x86_64's lib folder or bundled binares with crash
		# NOTE: this removes *target* libraries (glibc, libstdc++ and friends),
		# which on x86_64 are byte-identical duplicates of the ones in lib64/.
		# It has nothing to do with LLVM. The sysroot-only path below gets the
		# same treatment, applied in the emit step.
		find ${OutputDirLinux}/${ToolChainVersionName}/x86_64-unknown-linux-gnu/lib/ -maxdepth 1 -type f -delete

		# remove broken links before tar otherwise it will fail
		# currently, {sysroot}/lib/bfd-plugins/liblto_plugin points to a non-existent liblto_plugin in {sysroot}/libexec
		find ${OutputDirLinux} -xtype l -delete

		tar czfhv /src/build/native-linux-${ToolChainVersionName}.tar.gz --hard-dereference ${ToolChainVersionName}
	else
		##########################################################################
		# Sysroot-only package. The compiler comes from EpicClang, so this
		# carries the sysroots plus the upstream sources they are built from,
		# which is the provenance record for what the sysroot was made against.
		#
		# TEMPORARY. Nothing consumes these tarballs, because EpicClang stages
		# the sysroot and its build/ provenance from the per-host zips produced
		# by the emit step, and building UE executables needs neither. They are
		# written so that the artifact stays available while the flow settles,
		# and they are not checked into the depot. Expect this whole branch to
		# be deleted once nothing is found to need it.
		#
		# The two layouts are not interchangeable, despite carrying the same
		# content. This tarball is rooted at ${SysrootName} and so unpacks at
		# the store root, whereas the zip is rooted at the host directory plus
		# build/ and unpacks one level further in, at <store>/${SysrootName}/.
		# A consumer has to know which one it was handed.
		#
		# There is one package per host, mirroring the per-host zips. The
		# sysroot content is duplicated across hosts, but the bin/ tools
		# genuinely differ.
		##########################################################################
		for host in HostLinux HostWin64; do
			SysrootPackageDir=${OutputDirLinux}/sysroot-package-${host}
			rm -rf ${SysrootPackageDir}
			mkdir -p ${SysrootPackageDir}/${SysrootName}

			cp -rf ${SysrootStageDir}/${SysrootName}/${host} ${SysrootPackageDir}/${SysrootName}/
			cp -rf build ${SysrootPackageDir}/${SysrootName}/

			# The staged sysroot is already free of broken links (and, for
			# HostLinux, of the x86_64 lib/ duplicates) from the emit step, but
			# build/ has not been through that, so sweep once more before tar
			# dereferences.
			find ${SysrootPackageDir} -xtype l -delete

			pushd ${SysrootPackageDir}
				tar czfhv /src/build/sysroot-${SysrootName}-${host}.tar.gz \
					--hard-dereference ${SysrootName}
			popd
		done
	fi
popd

# Pack Windows files. Only a vanilla run produces the Windows-hosted toolchain
# zip, which RunMe.bat extracts as the base of the Windows installer.
if [ "$BUILD_VANILLA_LLVM" = "1" ]; then
	# The Windows-hosted vanilla toolchain takes compiler-rt, libc++ and
	# llvm-symbolizer from the Linux tree. This runs here rather than in the
	# Windows copy step, because the aarch64 runtimes only exist once the
	# runtime build above has run.
	for arch in $TARGETS; do
		pushd ${OutputDirWindows}/$arch/
			# Copy compiler-rt
			cp -r -L ${OutputDirLinux}/$arch/lib/clang lib/

			# copy libc++ from the linux builds so that we don't need to build it again in windows
			cp -r -L ${OutputDirLinux}/$arch/include/c++/v1 include/c++
			cp -r -L ${OutputDirLinux}/$arch/lib64/libc++* lib64

			# Copy linux llvm-symbolizer so that we can resolve ASan hits
			cp -r -L ${OutputDirLinux}/$arch/bin/llvm-symbolizer bin
		popd
	done

	pushd ${OutputDirWindows}
		mkdir -p build/{src,scripts}
		copy_ct_tarballs /src/build/build-windows-x86_64-unknown-linux-gnu/.build/tarballs build/src
		copy_ct_tarballs /src/build/build-windows-aarch64-unknown-linux-gnueabi/.build/tarballs build/src
		zip -r /src/build/llvm-${LLVM_VERSION}-github-snapshot.src.zip /src/build/llvm-src
		cp -f /src/build/*.src.zip build/src
		cp -f /src/*.{config,sh,nsi,bat} build/scripts

		zip -r /src/build/${ToolChainVersionName}-windows.zip *
	popd
fi

echo done.

