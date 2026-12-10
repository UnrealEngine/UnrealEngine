// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "AmbientLightingVolumeCaptureId.h"
#include "Components/SceneComponent.h"
#include "Math/Color.h"
#include "Rendering/AmbientLightingVolumeState.h"
#include "StateStream/AmbientLightingVolumeStateStream.h"
#include "Templates/RefCounting.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "AmbientLightingVolumeComponent.generated.h"

class UTextureCube;

UENUM()
enum class UAmbientLightingVolumeComponentShape : uint8
{
	Box = 0,
	Sphere = 1,
};

UENUM()
enum class UAmbientLightingVolumeComponentBlendMode : uint8
{
	Multiply = 0,
	AlphaBlend = 1,
};

/** Where, if anywhere, an ambient lighting volume's scene capture gets its cubemap content from. */
UENUM()
enum class EAmbientLightingVolumeCaptureSource : uint8
{
	/** No scene capture. The volume may still contribute sky lighting tint. */
	None,
	/**
	 * Render the scene into this volume's cubemap at runtime, timesliced across frames.
	 * Use r.ReflectionCapture.Runtime.Mode to determine if captures should update continuously in real-time, or be manually updated via RefreshCapture().
	 */
	RuntimeCapture,
	/** Fill this volume's cubemap from a cubemap asset in project content. Not subject to capture budgeting. */
	SpecifiedCubemap,
};

UCLASS(ClassGroup = Rendering, collapsecategories, hidecategories = (Object, Mobility, Activation, "Components|Activation"), editinlinenew, meta = (BlueprintSpawnableComponent, DevelopmentStatus = "Experimental"), MinimalAPI)
class UAmbientLightingVolumeComponent : public USceneComponent
{
	GENERATED_UCLASS_BODY()

	~UAmbientLightingVolumeComponent();

	/** Shape of the ambient lighting volume. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Rendering")
	UAmbientLightingVolumeComponentShape VolumeShape = UAmbientLightingVolumeComponentShape::Box;

	/** The distance over which the volume's influence transitions from full to zero. Does not apply to spherical scene captures. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, interp, Category = "Rendering", meta = (UIMin = 0.1, UIMax = 1000, ClampMin = 0.1, SliderExponent = 2.0))
	float SoftTransitionDistance = 50.0f;

	/**
	 * If > 0, this is the distance in Centimeter from the view to the volume center beyond which the volume is culled entirely.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, interp, Category = "Rendering", meta = (UIMin = 0, UIMax = 100000, ClampMin = 0))
	float CullDistance = 0.0f;

	/** The range in Centimeter in front of CullDistance over which the volume progressively fades out. 0 culls the volume without fading. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, interp, Category = "Rendering", meta = (EditCondition = "CullDistance > 0", UIMin = 0, UIMax = 10000, ClampMin = 0))
	float CullDistanceFadeRange = 1000.0f;

	/** Whether to apply a tint to the skylighting contribution of this volume. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, interp, Category = "Sky Lighting Tint")
	bool bUseSkyLightingTint = true;

	/** Whether to accumulate tint using multiply or alpha blend operation. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, interp, Category = "Sky Lighting Tint", meta = (EditCondition = "bUseSkyLightingTint"))
	UAmbientLightingVolumeComponentBlendMode BlendMode = UAmbientLightingVolumeComponentBlendMode::Multiply;

	/** 
	 * Tint applied to the diffuse sky lighting contribution of this volume. 1 is neutral, below 1 darkens and above 1 brightens. Values above 1 are allowed but not recommended.
	 * Requires r.AmbientLightingVolume.EnableForLumen=1 to work with Lumen. In this case, it is only applied on the SkyLight contribution and the skylight leaking component.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, interp, Category = "Sky Lighting Tint", meta = (EditCondition = "bUseSkyLightingTint", DisplayName = "Diffuse Tint", ClampMin = 0.0, UIMin = 0.0, UIMax = 2.0, HideAlphaChannel))
	FLinearColor DiffuseTint = FLinearColor::Gray;

	/** 
	 * Tint applied to the specular sky lighting contribution of this volume. 1 is neutral, below 1 darkens and above 1 brightens. Values above 1 are allowed but not recommended. 
	 * Requires r.AmbientLightingVolume.EnableForLumen=1 to work with Lumen. In this case, it is only applied on the SkyLight contribution and the skylight leaking component.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, interp, Category = "Sky Lighting Tint", meta = (EditCondition = "bUseSkyLightingTint", DisplayName = "Specular Tint", ClampMin = 0.0, UIMin = 0.0, UIMax = 2.0, HideAlphaChannel))
	FLinearColor SpecularTint = FLinearColor::White;

	/**
	 * The priority can be used as a way to override the sorting by distance.
	 * When the number of volumes exceeds r.AmbientLightingVolume.MaxInstanceCount, volumes will be prioritized first by volume sort priority, then by distance.
	 * A higher value will have the volume composed above lower priority values.  The range is [-127, 127].
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, interp, Category = "Sky Lighting Tint", meta = (EditCondition = "bUseSkyLightingTint", UIMin = "-127", UIMax = "127", ClampMin = -127, ClampMax = 127))
	int32 VolumeSortPriority = 0;

	/**
	 * Where this volume's scene capture gets its content from, or None for no scene capture.
	 * Captures will not be registered with the scene if bApplySpecular and bApplyDiffuse are both false.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Scene Capture")
	EAmbientLightingVolumeCaptureSource CaptureSource = EAmbientLightingVolumeCaptureSource::None;

	/** Whether or not the scene capture contributes specular reflections. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Scene Capture", meta=(EditCondition="CaptureSource != EAmbientLightingVolumeCaptureSource::None"))
	bool bApplySpecular = true;

	/**
	 * Whether or not the scene capture should contribute diffuse irradiance. Requires an additional convolve step on the base cubemap.
	 * Note that calculating diffuse irradiance requires capturing and/or uploading the specular cubemap, so enabling diffuse incurs some of the cost of the specular path even if specular is disabled.
	 * Additionally, diffuse replaces the bottom mips of the specular cubemap, so enabling it may alter the appearance of rough specular reflections within the volume.
	 * Requires r.ReflectionCapture.DiffuseFromCapture=1 at cook time. Currently unsupported when Lumen is active.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Scene Capture", meta=(EditCondition="CaptureSource != EAmbientLightingVolumeCaptureSource::None"))
	bool bApplyDiffuse = true;

	/**
	 * Cubemap to use for the scene capture if CaptureSource is set to SpecifiedCubemap.
	 * Multiple ALVs using the same Cubemap UTexture (with the same SourceCubemapAngle and bApplyDiffuse) can share a single cubemap array slot on the GPU.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Scene Capture", meta=(EditCondition="CaptureSource == EAmbientLightingVolumeCaptureSource::SpecifiedCubemap", EditConditionHides))
	TObjectPtr<class UTextureCube> Cubemap;

	/**
	 * Angle to rotate the source cubemap about the vertical axis when CaptureSource is set to SpecifiedCubemap.
	 * Note that two ALVs with the same Cubemap but different SourceCubemapAngles cannot share a slot on the GPU.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Scene Capture", meta=(EditCondition="CaptureSource == EAmbientLightingVolumeCaptureSource::SpecifiedCubemap", EditConditionHides, UIMin = "0", UIMax = "360"))
	float SourceCubemapAngle = 0.0f;

	/** Post process material applied to runtime scene captures. Must use Blendable Location "Scene Color Before Bloom". */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Scene Capture", meta=(EditCondition="CaptureSource == EAmbientLightingVolumeCaptureSource::RuntimeCapture", EditConditionHides))
	TObjectPtr<class UMaterialInterface> PostProcessMaterial;

	/** If > 0, sets a maximum render distance override.  Can be used to cull distant objects if in an enclosed area like a hallway or room. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Scene Capture", meta=(EditCondition="CaptureSource == EAmbientLightingVolumeCaptureSource::RuntimeCapture", EditConditionHides, UIMin="0", UIMax="100000"))
	float MaxViewDistance = 0.0f;

	/**
	 * When true, the runtime capture renders with a finite far clipping plane. Requires MaxViewDistance > 0 to take effect.  Useful to
	 * exclude distant geometry such as translucent Sky from the captured cubemap, to prevent it from overwriting sky cubemap pixels.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Scene Capture", meta=(EditCondition="CaptureSource == EAmbientLightingVolumeCaptureSource::RuntimeCapture", EditConditionHides))
	bool bFiniteFarPlane = false;

	/** Skylight scale factor applied to runtime scene capture. Represents amount of sky light to leak where the sky isn't otherwise visible (so pitch black areas have some light). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Scene Capture", meta=(EditCondition="CaptureSource == EAmbientLightingVolumeCaptureSource::RuntimeCapture", EditConditionHides, ClampMin = 0.0))
	FLinearColor RuntimeSkylightScale = FLinearColor(0.1f, 0.1f, 0.1f);

	/** A brightness control to scale the capture's intensity. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Scene Capture", meta=(EditCondition="CaptureSource != EAmbientLightingVolumeCaptureSource::None", UIMin = ".5", UIMax = "4"))
	float Brightness = 1.0f;

	/** World space offset to apply before capturing. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Scene Capture", AdvancedDisplay, meta=(EditCondition="CaptureSource == EAmbientLightingVolumeCaptureSource::RuntimeCapture", EditConditionHides))
	FVector CaptureOffset = FVector::ZeroVector;

	/** Replaced by CaptureSource. True maps to RuntimeCapture, false to None; converted in PostLoad. */
	UPROPERTY()
	bool bUseRuntimeReflectionCapture_DEPRECATED = false;

	/**
	 * Sets the tint applied to this volume's diffuse sky lighting contribution.
	 */
	UFUNCTION(BlueprintCallable, Category = "Sky Lighting Tint")
	ENGINE_API void SetDiffuseTint(FLinearColor NewValue);

	/**
	 * Sets the tint applied to this volume's specular sky lighting contribution.
	 */
	UFUNCTION(BlueprintCallable, Category = "Sky Lighting Tint")
	ENGINE_API void SetSpecularTint(FLinearColor NewValue);

	/**
	 * Enables or disables this volume's sky lighting tint contribution.
	 */
	UFUNCTION(BlueprintCallable, Category = "Sky Lighting Tint")
	ENGINE_API void SetUseSkyLightingTint(bool bNewValue);

	/**
	 * Sets the sky lighting tint sort priority, clamped to [-127, 127].
	 * When the number of volumes exceeds r.AmbientLightingVolume.MaxInstanceCount, volumes to render will be chosen first by priority, then by distance.
	 */
	UFUNCTION(BlueprintCallable, Category = "Sky Lighting Tint")
	ENGINE_API void SetVolumeSortPriority(int32 NewValue);

	/**
	 * Sets the distance over which the volume's influence transitions from full to zero. Clamped to a minimum of 0.1.
	 * Does not apply to spherical scene captures.
	 */
	UFUNCTION(BlueprintCallable, Category = "Rendering")
	ENGINE_API void SetSoftTransitionDistance(float NewValue);

	/**
	 * Sets the distance from the view to the volume center beyond which the volume is culled entirely. Clamped to a minimum of 0, which disables culling.
	 */
	UFUNCTION(BlueprintCallable, Category = "Rendering")
	ENGINE_API void SetCullDistance(float NewValue);

	/**
	 * Sets the range in front of CullDistance over which the volume progressively fades out.
	 */
	UFUNCTION(BlueprintCallable, Category = "Rendering")
	ENGINE_API void SetCullDistanceFadeRange(float NewValue);

	/**
	 * Sets the shape of the ambient lighting volume. Out-of-range values are rejected with a warning.
	 */
	UFUNCTION(BlueprintCallable, Category = "Rendering")
	ENGINE_API void SetVolumeShape(UAmbientLightingVolumeComponentShape NewValue);

	/**
	 * Sets the blend mode of the volume. Out-of-range values are rejected with a warning.
	 */
	UFUNCTION(BlueprintCallable, Category = "Rendering")
	ENGINE_API void SetBlendMode(UAmbientLightingVolumeComponentBlendMode NewValue);

	/**
	 * Request this runtime capture to refresh on the next available frame. If bFastRender is true, the capture renders all
	 * 6 faces in a single frame rather than timeslicing across frames. If bSmoothBlend is true and a blend slot is available
	 * (see r.ReflectionCapture.Runtime.SmoothBlendSlots), the capture will cross-fade from its old content to the newly
	 * rendered content over r.ReflectionCapture.Runtime.SmoothBlendTime seconds; if no slot is free the refresh pops.
	 */
	UFUNCTION(BlueprintCallable, Category = "Scene Capture", meta = (AdvancedDisplay = "bFastRender,bSmoothBlend"))
	ENGINE_API void RefreshCapture(bool bFastRender = false, bool bSmoothBlend = false);

public:

	//~ Begin UObject Interface
	virtual void PostLoad() override;
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif // WITH_EDITOR
	//~ End UObject Interface

	// Tint is not restricted to [0,1]  but a large finite is still enforced as a sanity bound.
	static constexpr float MaxTint = 65504.0f; // Largest finite half float value.

protected:
	//~ Begin UActorComponent Interface.
	virtual void CreateRenderState_Concurrent(FRegisterComponentContext* Context) override;
	virtual void SendRenderTransform_Concurrent() override;
	virtual void DestroyRenderState_Concurrent() override;
	//~ End UActorComponent Interface.

private:
	/**
	 * Writes the changed component transform to the existing entity instead of recreating the render state, which would cost a
	 * full scene recapture.
	 */
	void SendRenderTransformCommand();

	/**
	 * Writes the changed component parameters to the existing entity instead of recreating the render state, which would cost a
	 * full scene recapture.
	 */
	void SendRenderDataCommand();

	/**
	 * Applies a bUseSkyLightingTint change, choosing between a live entity update and a render state recreate depending
	 * on whether an entity currently exists.
	 */
	void ApplySkyLightingTintEnabledChange();

#if WITH_EDITOR
	/**
	 * Requests a re-render of this volume's runtime scene capture after an edit, so its content tracks the volume's
	 * parameters and transform. Editor (non-game) worlds only. In PIE and in game, refreshes are driven explicitly by
	 * RefreshCapture().
	 */
	void RequestEditorRecapture();
#endif // WITH_EDITOR

	/** Last frame this runtime scene capture was rendered. */
	uint32 RuntimeLastRenderedFrame = 0;

	/**
	 * Fade-in/out state for runtime captures, for when captures go in or out of budget.  The current blend value at a given
	 * time is computed by applying a CVar specified fade delta rate, relative to RuntimeFade.StartTime.  The FScene friend class
	 * handles the fade, so all the related data and members can be private.
	 */
	struct FRuntimeFade
	{
		float StartValue = 1.0f;
		float TargetValue = 1.0f;
		double StartTime = 0.0;
	};
	FRuntimeFade RuntimeFade;

	/** Propagates fade state to the render thread, keyed by CaptureRecord.Id. */
	struct FRuntimeFadeEntry : FRuntimeFade
	{
		FAmbientLightingVolumeCaptureId Id;
	};

	/** When true, the capture will be prioritized for update on the next frame, then this flag is cleared. */
	bool bRefreshRequested = false;

	/** When true, the capture's next update renders all 6 faces in one frame instead of timeslicing; cleared after processing. */
	bool bFastRenderRequested = false;

	/** When true, the capture's next refresh attempts to cross-fade from old to new content; cleared after processing. */
	bool bSmoothBlendRequested = false;

	/**
	 * Flag set at the start of time slicing of a capture being refreshed; cleared after last timeslice renders.  Used by
	 * the budget loop to differentiate fading in and refreshed captures.  The former need to initialize their fade to
	 * zero for when timeslicing finishes, while the latter should do nothing, as the capture is assumed to already be
	 * in the process of fading in, or fully faded in.
	 */
	bool bRefreshInFlight = false;

	/** What the game thread capture budget reads of the current render state, as the renderer owns the proxy. */
	struct FCaptureRecord
	{
		FAmbientLightingVolumeBuildSettings Settings;

		/** Weak: a cubemap collected before its fill skips the fill. */
		TWeakObjectPtr<UTextureCube> SourceCubemap;
		TRefCountPtr<FAmbientLightingVolumeViewFeedback> ViewFeedback;

		FAmbientLightingVolumeCaptureId Id;
	};
	FCaptureRecord CaptureRecord;

	bool IsInRenderScene() const
	{
		return StateStreamHandle.IsHandleValid();
	}

	/** Game thread, with render state. See FAmbientLightingVolumeViewFeedback. */
	bool IsWithinCullDistanceOfAnyViewGT() const
	{
		return CaptureRecord.ViewFeedback->IsWithinCullDistanceOfAnyViewGT(CullDistance);
	}

	/** Reset all runtime capture related state. */
	void RuntimeCaptureResetState()
	{
		RuntimeLastRenderedFrame = 0;
		RuntimeFade = {};
		bRefreshRequested = false;
		bFastRenderRequested = false;
		bSmoothBlendRequested = false;
		bRefreshInFlight = false;
	}

	/** True if the current fade state is heading toward 0 (capture is exiting the budget). */
	bool IsRuntimeCaptureFadingOut() const
	{
		return RuntimeFade.TargetValue == 0.0f;
	}

	/** Compute the current blend value for the supplied time and fade duration. */
	ENGINE_API float ComputeCurrentRuntimeCaptureFade(double Now, float Duration) const;

	/** Begin a fade toward 1 (active), from StartValue.  Used for initial activation or reversing a fade-out. */
	ENGINE_API void RuntimeCaptureFadeIn(double Now, float FromValue, TArray<FRuntimeFadeEntry>& BlendQueue);

	/** Begin a fade toward 0 (eviction) starting from the current blend value. */
	ENGINE_API void RuntimeCaptureFadeOut(double Now, float FromValue, TArray<FRuntimeFadeEntry>& BlendQueue);

	/** Set fade to given steady state value. */
	ENGINE_API void RuntimeCaptureFadeSet(float Value, TArray<FRuntimeFadeEntry>& BlendQueue);

	friend class FScene;
	friend class FReflectionEnvironmentSceneData;
	friend class FReflectionEnvironmentSceneExtension;

	DECLARE_STATE_STREAM_HANDLE(UE::StateStream::AmbientLightingVolume::FEntity)
};
