// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#if WITH_EDITOR

/**
 * Editor-side preview-platform operations callable from the runtime Engine module.
 *
 * Rather than return FPreviewPlatformInfo, its two needed accessors are exposed as getters
 * returning plain types:
 *   GetPreviewConstrainedAspectRatio() == GEditor->PreviewPlatform.GetConstrainedAspectRatio()
 *   GetPreviewSafeZones()             == GEditor->PreviewPlatform.GetSafeZones()
 */
class IEditorPreviewPlatformProvider
{
public:
	virtual ~IEditorPreviewPlatformProvider() = default;

	/** GEditor->IsPreviewPlatformActive(). */
	virtual bool IsPreviewPlatformActive() const = 0;

	/** GEditor->GetAllowConstrainedAspectRatioInPreview(). */
	virtual bool GetAllowConstrainedAspectRatioInPreview() const = 0;

	/** GEditor->GetFlipConstrainedAspectRatioInPreview(). */
	virtual bool GetFlipConstrainedAspectRatioInPreview() const = 0;

	/** GEditor->PreviewPlatform.GetConstrainedAspectRatio(). */
	virtual float GetPreviewConstrainedAspectRatio() const = 0;

	/** GEditor->PreviewPlatform.GetSafeZones(). */
	virtual FVector4f GetPreviewSafeZones() const = 0;

	/** GEditor->TogglePreviewPlatform(). */
	virtual void TogglePreviewPlatform() = 0;

	/** GEditor->BuildReflectionCaptures(). */
	virtual void BuildReflectionCaptures() = 0;
};

ENGINE_API void SetEditorPreviewPlatformProvider(IEditorPreviewPlatformProvider* InProvider);
ENGINE_API IEditorPreviewPlatformProvider* GetEditorPreviewPlatformProvider();

#endif // WITH_EDITOR
