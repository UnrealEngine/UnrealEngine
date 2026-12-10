// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DXCWrapper.h"
#include "Containers/StringView.h"
#include "HAL/PlatformProcess.h"
#include "HAL/FileManager.h"
#include "Templates/RefCounting.h"
#include "Misc/Paths.h"
#include "Hash/xxhash.h"
#include "Misc/FileHelper.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#endif // PLATFORM_WINDOWS

static TRefCountPtr<FDllHandle> GDxilHandle;
static TRefCountPtr<FDllHandle> GDxcHandle;
static TRefCountPtr<FDllHandle> GShaderConductorHandle;

#if PLATFORM_WINDOWS
namespace UE::DXCWrapper::Private
{
	template <typename T>
	static bool ReadPEValue(TConstArrayView64<uint8> Image, uint64 Offset, T& OutValue)
	{
		if (Offset + sizeof(T) > uint64(Image.Num()))
		{
			return false;
		}
		FMemory::Memcpy(&OutValue, Image.GetData() + Offset, sizeof(T));
		return true;
	}

	/**
	 * Hashes a PE image the way ImageGetDigestStream(CERT_PE_IMAGE_DIGEST_ALL_IMPORT_INFO | CERT_PE_IMAGE_DIGEST_RESOURCES)
	 * does on Windows: the headers up to the end of the section table with the checksum and the security directory entry
	 * zeroed, followed by the raw data of every section in section table order. Data that isn't part of a section, like
	 * an appended Authenticode signature, is not included. Implemented here because Wine's ImageGetDigestStream only
	 * digests a subset of the sections, which made the hash depend on the host the shader compiler runs on.
	 */
	static bool GetPEImageDigest(TConstArrayView64<uint8> Image, uint64& OutDigest)
	{
		constexpr uint16 DosSignature = 0x5A4D; // MZ
		constexpr uint32 NtSignature = 0x00004550; // PE\0\0
		constexpr uint16 OptionalHeaderMagicPE32 = 0x10B;
		constexpr uint16 OptionalHeaderMagicPE32Plus = 0x20B;
		constexpr uint64 SectionHeaderSize = 40;
		constexpr uint64 SecurityDirectoryIndex = 4;

		uint16 DosMagic = 0;
		uint32 NtHeadersOffset = 0;
		uint32 Signature = 0;
		if (!ReadPEValue(Image, 0, DosMagic) || DosMagic != DosSignature
			|| !ReadPEValue(Image, 0x3C, NtHeadersOffset)
			|| !ReadPEValue(Image, NtHeadersOffset, Signature) || Signature != NtSignature)
		{
			return false;
		}

		const uint64 FileHeaderOffset = uint64(NtHeadersOffset) + 4;
		uint16 NumSections = 0;
		uint16 OptionalHeaderSize = 0;
		uint16 OptionalHeaderMagic = 0;
		const uint64 OptionalHeaderOffset = FileHeaderOffset + 20;
		if (!ReadPEValue(Image, FileHeaderOffset + 2, NumSections)
			|| !ReadPEValue(Image, FileHeaderOffset + 16, OptionalHeaderSize)
			|| !ReadPEValue(Image, OptionalHeaderOffset, OptionalHeaderMagic))
		{
			return false;
		}

		if (OptionalHeaderMagic != OptionalHeaderMagicPE32 && OptionalHeaderMagic != OptionalHeaderMagicPE32Plus)
		{
			return false;
		}

		const uint64 ChecksumOffset = OptionalHeaderOffset + 64;
		const uint64 DataDirectoryOffset = OptionalHeaderOffset + (OptionalHeaderMagic == OptionalHeaderMagicPE32Plus ? 112 : 96);
		const uint64 SecurityDirectoryOffset = DataDirectoryOffset + SecurityDirectoryIndex * 8;
		const uint64 SectionTableOffset = OptionalHeaderOffset + OptionalHeaderSize;
		const uint64 HeadersEnd = SectionTableOffset + NumSections * SectionHeaderSize;
		if (HeadersEnd > uint64(Image.Num()) || SecurityDirectoryOffset + 8 > SectionTableOffset)
		{
			return false;
		}

		FXxHash64Builder Hasher;

		TArray<uint8, TInlineAllocator<4096>> Headers(Image.GetData(), int32(HeadersEnd));
		FMemory::Memzero(Headers.GetData() + ChecksumOffset, 4);
		FMemory::Memzero(Headers.GetData() + SecurityDirectoryOffset, 8);
		Hasher.Update(Headers.GetData(), Headers.Num());

		for (uint64 SectionIndex = 0; SectionIndex < NumSections; ++SectionIndex)
		{
			const uint64 SectionHeaderOffset = SectionTableOffset + SectionIndex * SectionHeaderSize;
			uint32 SizeOfRawData = 0;
			uint32 PointerToRawData = 0;
			if (!ReadPEValue(Image, SectionHeaderOffset + 16, SizeOfRawData)
				|| !ReadPEValue(Image, SectionHeaderOffset + 20, PointerToRawData))
			{
				return false;
			}

			if (SizeOfRawData == 0 || PointerToRawData == 0)
			{
				continue;
			}

			if (uint64(PointerToRawData) + SizeOfRawData > uint64(Image.Num()))
			{
				return false;
			}

			Hasher.Update(Image.GetData() + PointerToRawData, SizeOfRawData);
		}

		OutDigest = Hasher.Finalize().Hash;
		return true;
	}
}
#endif // PLATFORM_WINDOWS

static FString GetShaderConductorBinariesDir()
{
#if PLATFORM_WINDOWS
#if PLATFORM_CPU_ARM_FAMILY && !PLATFORM_WINDOWS_ARM64EC
	return FPaths::EngineDir() / TEXT("Binaries/ThirdParty/ShaderConductor/WinArm64");
#else
	return FPaths::EngineDir() / TEXT("Binaries/ThirdParty/ShaderConductor/Win64");
#endif
#elif PLATFORM_MAC
	return FPaths::EngineDir() / TEXT("Binaries/ThirdParty/ShaderConductor/Mac");
#elif PLATFORM_LINUX && PLATFORM_CPU_X86_FAMILY
	return FPaths::EngineDir() / TEXT("Binaries/ThirdParty/ShaderConductor/Linux/x86_64-unknown-linux-gnu");
#else
	return FString();
#endif
}

/** Returns a hash of the ShaderConductorVersion.txt beside the ShaderConductor binaries, or 0 if there is none. */
static uint64 GetDeclaredToolchainVersion()
{
	static const uint64 DeclaredVersion = []
	{
		const FString BinariesDir = GetShaderConductorBinariesDir();
		if (BinariesDir.IsEmpty())
		{
			return uint64(0);
		}

		TArray<uint8> Contents;
		if (!FFileHelper::LoadFileToArray(Contents, *(BinariesDir / TEXT("ShaderConductorVersion.txt")), FILEREAD_Silent))
		{
			return uint64(0);
		}

		const FUtf8StringView Version = FUtf8StringView(reinterpret_cast<const UTF8CHAR*>(Contents.GetData()), Contents.Num()).TrimStartAndEnd();
		if (Version.IsEmpty())
		{
			return uint64(0);
		}

		return FXxHash64::HashBuffer(Version.GetData(), Version.Len()).Hash;
	}();
	return DeclaredVersion;
}

static uint64 GetLoadedModuleVersion(const TCHAR* ModuleName)
{
#if PLATFORM_WINDOWS
	HMODULE ModuleDll = ::GetModuleHandleW(ModuleName);
	if (ModuleDll == nullptr)
	{
		return 0;
	}

	TCHAR DllPath[4096] = {};
	int32 PathLen = ::GetModuleFileNameW(ModuleDll, DllPath, UE_ARRAY_COUNT(DllPath));
	if (PathLen == 0)
	{
		return 0;
	}
	check(PathLen < UE_ARRAY_COUNT(DllPath));

	TArray64<uint8> Image;
	const bool bLoaded = FFileHelper::LoadFileToArray(Image, DllPath);
	checkf(bLoaded, TEXT("Failed to read %s"), DllPath);

	uint64 Digest = 0;
	const bool bResult = UE::DXCWrapper::Private::GetPEImageDigest(Image, Digest);
	checkf(bResult, TEXT("Failed to parse PE image %s"), DllPath);

	return Digest;
#else // PLATFORM_WINDOWS
	return 0;
#endif // PLATFORM_WINDOWS
}

FDllHandle::FDllHandle(const TCHAR* InFilename)
{
#if PLATFORM_WINDOWS
	check(InFilename && *InFilename);
	FString ModulePath = GetShaderConductorBinariesDir() / InFilename;
	Handle = FPlatformProcess::GetDllHandle(*ModulePath);
	checkf(Handle, TEXT("Failed to load module: %s"), *ModulePath);
#endif
}

FDllHandle::~FDllHandle()
{
	if (Handle)
	{
		FPlatformProcess::FreeDllHandle(Handle);
		Handle = nullptr;
	}
}


FDxcModuleWrapper::FDxcModuleWrapper()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FDxcModuleWrapper::FDxcModuleWrapper);

	if (!GDxcHandle.IsValid())
	{
		GDxilHandle = new FDllHandle(TEXT("dxil.dll"));
		GDxcHandle = new FDllHandle(TEXT("dxcompiler.dll"));
	}
	else
	{
		GDxilHandle->AddRef();
		GDxcHandle->AddRef();
	}

	static uint64 DxcVersion = []
	{
		const uint64 DeclaredVersion = GetDeclaredToolchainVersion();
		return DeclaredVersion ? DeclaredVersion : GetLoadedModuleVersion(TEXT("dxcompiler.dll"));
	}();

	// If dxil.dll is present, it's automatically loaded by dxcompiler.dll and used for validation and signing.
	// If dxil.dll is not present, shaders will silently be unsigned and will fail to load outside of development environment.
	// This must be taken into account when computing DDC key for D3D shaders.
	static uint64 DxilVersion = GetLoadedModuleVersion(TEXT("dxil.dll"));

	ModuleVersionHash = HashCombine(GetTypeHash(DxcVersion), GetTypeHash(DxilVersion));
}

FDxcModuleWrapper::~FDxcModuleWrapper()
{
	GDxcHandle.SafeRelease();
	GDxilHandle.SafeRelease();
}


FShaderConductorModuleWrapper::FShaderConductorModuleWrapper()
{
	if (!GShaderConductorHandle.IsValid())
	{
		GShaderConductorHandle = new FDllHandle(TEXT("ShaderConductor.dll"));
	}
	else
	{
		GShaderConductorHandle->AddRef();
	}

	if (const uint64 DeclaredVersion = GetDeclaredToolchainVersion())
	{
		ModuleVersionHash = GetTypeHash(DeclaredVersion);
		return;
	}

	static uint64 DllVersion = GetLoadedModuleVersion(TEXT("ShaderConductor.dll"));

	ModuleVersionHash = HashCombine(GetTypeHash(DllVersion), FDxcModuleWrapper::GetModuleVersionHash());
}

FShaderConductorModuleWrapper::~FShaderConductorModuleWrapper()
{
	GShaderConductorHandle.SafeRelease();
}
