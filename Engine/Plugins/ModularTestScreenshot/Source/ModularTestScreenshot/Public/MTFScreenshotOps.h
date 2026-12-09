// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "UObject/ObjectMacros.h"

#include "E2E/MTFOpRegistry.h"

#include "MTFScreenshotOps.generated.h"

USTRUCT(BlueprintType)
struct FMTFScreenshotResult
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "MTF|Screenshot")
	FString FilePath;

	UPROPERTY(BlueprintReadOnly, Category = "MTF|Screenshot")
	FString ErrorText;

	UPROPERTY(BlueprintReadOnly, Category = "MTF|Screenshot")
	int32 Width = 0;

	UPROPERTY(BlueprintReadOnly, Category = "MTF|Screenshot")
	int32 Height = 0;

	MODULARTESTSCREENSHOT_API bool IsValid() const;
};

/**
 * Not FScreenshotRequest: that is a process-global slot the PIE editor viewport consumes first.
 * Captures the last frame the role rendered, including any on-screen debug messages.
 * A role that cannot render returns an error; a suite that needs one declares WithRendering and
 * skips on a host with no renderer rather than reaching here.
 */
UCLASS(MinimalAPI)
class UMTFScreenshotClientOps : public UMTFClientOpHandler
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, Category = "MTF|Screenshot")
	MODULARTESTSCREENSHOT_API FMTFScreenshotResult CaptureScreenshot(const FString& BaseName);

private:
	MODULARTESTSCREENSHOT_API FMTFScreenshotResult CaptureScreenshot_Impl(const FString& BaseName);
};
