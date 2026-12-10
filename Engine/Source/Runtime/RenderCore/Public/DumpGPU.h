// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Misc/Build.h"
#include "Misc/WildcardString.h"
#include "RenderGraphFwd.h"
#include "UObject/NameTypes.h"

class IDumpGPUUploadServiceProvider
{
public:

	struct FDumpParameters
	{
		static constexpr const TCHAR* kServiceFileName = TEXT("Base/DumpService.json");

		FString Type;
		FString LocalPath;
		FString Time;

		FName CompressionName;
		FWildcardString CompressionFiles;

		RENDERCORE_API FString DumpServiceParametersFileContent() const;
		RENDERCORE_API bool DumpServiceParametersFile() const;
	};

	virtual void UploadDump(const FDumpParameters& Parameters) = 0;
	virtual ~IDumpGPUUploadServiceProvider() = default;

	static RENDERCORE_API IDumpGPUUploadServiceProvider* GProvider;
};

#if WITH_DUMPGPU

namespace UE::RenderCore::DumpGPU
{

RENDERCORE_API void TickEndFrame();

RENDERCORE_API bool IsDumpingFrame();

RENDERCORE_API bool ShouldCameraCut();

enum class ETextureCaptureAnchor : uint8
{
	PassOutputs,
	PassInputs,
};

/** Called at pass-setup time on the render thread when a registration matches a pass binding Texture. May add
 *  passes to GraphBuilder consuming Texture read-only; Texture and Pass are valid only within this builder. */
DECLARE_DELEGATE_ThreeParams(FTextureCaptureDelegate, FRDGBuilder& /*GraphBuilder*/, const FRDGPass* /*Pass*/, FRDGTextureRef /*Texture*/);

/** While a dump is armed, fires Delegate for each texture a matched pass binds on the Anchor side; PassWildcard
 *  matches the pass's full scope path, ResourceWildcard the texture name. Delivery is independent of the dump's
 *  unified filter; injected passes never fire delegates; registrations persist across dumps. Render thread only. */
RENDERCORE_API FDelegateHandle RegisterTextureCaptureDelegate(const FString& PassWildcard, const FString& ResourceWildcard, FTextureCaptureDelegate Delegate, ETextureCaptureAnchor Anchor = ETextureCaptureAnchor::PassOutputs);

/** Render thread only. */
RENDERCORE_API void UnregisterTextureCaptureDelegate(FDelegateHandle Handle);

class FDumpScope
{
public:
	RENDERCORE_API FDumpScope(bool bInCondition = true, const TCHAR* Cmd = TEXT(""), const TCHAR* Context = TEXT(""));

	~FDumpScope()
	{
		if (bCondition)
		{
			// Tick the dump GPU system again, which will end the active dump.
			TickEndFrame();
		}
	}

private:
	bool bCondition;
};

} // namespace  UE::RenderCore::DumpGPU

#else

namespace UE::RenderCore::DumpGPU
{

class FDumpScope
{
public:
	FDumpScope(bool bCondition = true, const TCHAR* Cmd = TEXT(""), const TCHAR* Context = TEXT("")) {}
};

} // namespace  UE::RenderCore::DumpGPU

#endif // WITH_DUMPGPU