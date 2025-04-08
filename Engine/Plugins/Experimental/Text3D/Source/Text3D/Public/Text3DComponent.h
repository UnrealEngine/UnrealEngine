// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Components/SceneComponent.h"
#include "Containers/Ticker.h"
#include "Text3DTypes.h"
#include "UObject/ObjectMacros.h"
#include "Text3DComponent.generated.h"

class FTextLayout;
class ITextLayoutMarshaller;
class UFont;
class UMaterialInterface;
class UText3DLayoutExtensionBase;
class UText3DGeometryExtensionBase;
class UText3DMaterialExtensionBase;
class UText3DRendererBase;
class UText3DRenderingExtensionBase;
class UText3DTransformExtensionBase;
struct FText3DShapedGlyphText;
struct FTypefaceEntry;

UCLASS(ClassGroup = (Text3D), PrioritizeCategories = "Text Layout Geometry Materials", meta = (BlueprintSpawnableComponent))
class TEXT3D_API UText3DComponent : public USceneComponent
{
	GENERATED_BODY()

public:
	UText3DComponent();

	/**
	 * Delegate called after text is rebuilt
	 */
	DECLARE_DYNAMIC_MULTICAST_DELEGATE(FTextGenerated);

	/**
	 * Delegate called after text is rebuilt
	 */
	DECLARE_MULTICAST_DELEGATE(FTextGeneratedNative);
	FTextGeneratedNative::RegistrationType& OnTextGenerated()
	{
		return TextGeneratedNativeDelegate;
	}
	
	DECLARE_MULTICAST_DELEGATE_TwoParams(FTextUpdated, UText3DComponent*, EText3DRendererFlags);
	FTextUpdated::RegistrationType& OnTextPostUpdate()
	{
		return TextPostUpdateDelegate;
	}

	FTextUpdated::RegistrationType& OnTextPreUpdate()
	{
		return TextPreUpdateDelegate;
	}

	/** Get the text value and signal the primitives to be rebuilt */
	const FText& GetText() const
	{
		return Text;
	}

	const FText& GetFormattedText() const;

	/** Set the text value and signal the primitives to be rebuilt */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetText(const FText& Value);

	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetEnforceUpperCase(bool bInEnforceUpperCase);

	bool GetEnforceUpperCase() const
	{
		return bEnforceUpperCase;
	}

	/**
	 * Returns the Text property, after being formatted by the FormatText virtual function.
	 * If FormatText is not overriden, the return FText will be the same as the Text property.
	 */
	UFUNCTION(BlueprintCallable, Category = "Text3D")
	FText GetFormattedText();

	/** Get the text font and signal the primitives to be rebuilt */
	UFont* GetFont() const
	{
		return Font;
	}

	/** Set the text font and signal the primitives to be rebuilt */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetFont(UFont* InFont);

	/** Set whether an outline is applied. */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetHasOutline(const bool bValue);

	/** Set the outline width. */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetOutlineExpand(const float Value);

	/** Set the text extrusion size and signal the primitives to be rebuilt */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetExtrude(const float Value);

	/** Set the 3d bevel value */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetBevel(const float Value);

	/** Set the 3d bevel type */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetBevelType(const EText3DBevelType Value);

	/** Set the amount of segments that will be used to tessellate the Bevel */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetBevelSegments(const int32 Value);

	/** Get the text front material */
	UMaterialInterface* GetFrontMaterial() const;

	/** Set the text front material */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetFrontMaterial(UMaterialInterface* Value);

	/** Get the text bevel material */
	UMaterialInterface* GetBevelMaterial() const;

	/** Set the text bevel material */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetBevelMaterial(UMaterialInterface* Value);
	
	/** Get the text extrude material */
	UMaterialInterface* GetExtrudeMaterial() const;

	/** Set the text extrude material */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetExtrudeMaterial(UMaterialInterface* Value);

	/** Get the text back material */
	UMaterialInterface* GetBackMaterial() const;

	/** Set the text back material */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetBackMaterial(UMaterialInterface* Value);

	/** Get the kerning value and signal the primitives to be rebuilt */
	float GetKerning() const;

	/** Set the kerning value and signal the primitives to be rebuilt */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetKerning(const float Value);

	/** Get the line spacing value and signal the primitives to be rebuilt */
	float GetLineSpacing() const;

	/** Set the line spacing value and signal the primitives to be rebuilt */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetLineSpacing(const float Value);

	/** Get the word spacing value and signal the primitives to be rebuilt */
	float GetWordSpacing() const;

	/** Set the word spacing value and signal the primitives to be rebuilt */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetWordSpacing(const float Value);

	/** Get the horizontal alignment value and signal the primitives to be rebuilt */
	EText3DHorizontalTextAlignment GetHorizontalAlignment() const;

	/** Set the horizontal alignment value and signal the primitives to be rebuilt */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetHorizontalAlignment(const EText3DHorizontalTextAlignment value);

	/** Get the vertical alignment and signal the primitives to be rebuilt */
	EText3DVerticalTextAlignment GetVerticalAlignment() const;

	/** Set the vertical alignment and signal the primitives to be rebuilt */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetVerticalAlignment(const EText3DVerticalTextAlignment value);

	/** Whether a maximum width is specified */
	bool HasMaxWidth() const;

	/** Enable / Disable a Maximum Width */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetHasMaxWidth(const bool Value);

	/** Get the Maximum Width - If width is larger, mesh will scale down to fit MaxWidth value */
	float GetMaxWidth() const;

	/** Set the Maximum Width - If width is larger, mesh will scale down to fit MaxWidth value */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetMaxWidth(const float Value);

	/** Get the Maximum Width Handling - Whether to wrap before scaling when the text size reaches the max width */
	EText3DMaxWidthHandling GetMaxWidthHandling() const;

	/** Set the Maximum Width Handling - Whether to wrap before scaling when the text size reaches the max width */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetMaxWidthHandling(const EText3DMaxWidthHandling Value);

	/** Whether a maximum height is specified */
	bool HasMaxHeight() const;

	/** Enable / Disable a Maximum Height */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetHasMaxHeight(const bool Value);

	/** Get the Maximum Height - If height is larger, mesh will scale down to fit MaxHeight value */
	float GetMaxHeight() const;

	/** Set the Maximum Height - If height is larger, mesh will scale down to fit MaxHeight value */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetMaxHeight(const float Value);

	/** Get if the mesh should scale proportionally when Max Width/Height is set */
	bool ScalesProportionally() const;

	/** Set if the mesh should scale proportionally when Max Width/Height is set */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetScaleProportionally(const bool Value);

	/** Get the value of CastShadow. */
	bool CastsShadow() const;

	/** Set the value of CastShadow. */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetCastShadow(bool NewCastShadow);

	/** Get whole text rendered bounds */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void GetBounds(FVector& Origin, FVector& BoxExtent) const;

	/** Get whole text rendered bounds */
	FBox GetBounds() const;

	/** Get the typeface */
	FName GetTypeface() const
	{
		return Typeface;
	}

	/** Set the typeface */
	void SetTypeface(const FName InTypeface);

	void SetTextRendererClass(const TSubclassOf<UText3DRendererBase>& InClass);
	
	TSubclassOf<UText3DRendererBase> GetTextRendererClass() const
	{
		return TextRendererClass;
	}

	const FText3DStatistics& GetStatistics() const
	{
		return Statistics;
	}

	EText3DRendererFlags GetUpdateFlags() const;
	void RequestUpdate(EText3DRendererFlags InFlags, bool bInImmediate = false);

	uint32 GetTypeFaceIndex() const;

	UText3DRendererBase* GetTextRenderer() const;

	UText3DLayoutExtensionBase* GetLayoutExtension() const
	{
		return LayoutExtension;
	}

	template <typename InType UE_REQUIRES(TIsDerivedFrom<InType, UText3DLayoutExtensionBase>::Value)>
	InType* GetCastedLayoutExtension() const
	{
		return Cast<InType>(LayoutExtension);
	}

	UText3DMaterialExtensionBase* GetMaterialExtension() const
	{
		return MaterialExtension;
	}

	template <typename InType UE_REQUIRES(TIsDerivedFrom<InType, UText3DMaterialExtensionBase>::Value)>
	InType* GetCastedMaterialExtension() const
	{
		return Cast<InType>(MaterialExtension);
	}

	UText3DGeometryExtensionBase* GetGeometryExtension() const
	{
		return GeometryExtension;
	}

	template <typename InType UE_REQUIRES(TIsDerivedFrom<InType, UText3DGeometryExtensionBase>::Value)>
	InType* GetCastedGeometryExtension() const
	{
		return Cast<InType>(GeometryExtension);
	}
	
	UText3DRenderingExtensionBase* GetRenderingExtension() const
	{
		return RenderingExtension;
	}
	
	template <typename InType UE_REQUIRES(TIsDerivedFrom<InType, UText3DRenderingExtensionBase>::Value)>
	InType* GetCastedRenderingExtension() const
	{
		return Cast<InType>(RenderingExtension);
	}

	TConstArrayView<UText3DTransformExtensionBase*> GetTransformExtensions() const
	{
		return TransformExtensions;
	}

protected:
	//~ Begin UActorComponent
	virtual void OnComponentCreated() override;
	virtual void OnComponentDestroyed(bool bInDestroyingHierarchy) override;
	virtual void OnRegister() override;
	virtual void OnUnregister() override;
	//~ End UActorComponent
	
	//~ Begin UObject
	virtual void Serialize(FArchive& InArchive) override;
	virtual void PostLoad() override;
	virtual void PostEditImport() override;
	virtual void PostDuplicate(EDuplicateMode::Type InDuplicateMode) override;
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	virtual void PostTransacted(const FTransactionObjectEvent& TransactionEvent) override;
#endif
	//~ End UObject

#if WITH_EDITOR
	friend class UText3DEditorFontSubsystem;

	DECLARE_DELEGATE_RetVal_OneParam(UFont*, FOnResolveFontByName, const FString& InFontName)
	static FOnResolveFontByName OnResolveFontByNameDelegate;

	/** Legacy : used to resolve font by their names */
	void SetFontByName(const FString& InFontName);
#endif

	/** Get the type faces supported for the current font */
	UFUNCTION()
	TArray<FName> GetTypefaceNames() const;

	/** Intercept and propagate a change on this component to all children. */
	virtual void OnVisibilityChanged() override;

	/** Intercept and propagate a change on this component to all children. */
	virtual void OnHiddenInGameChanged() override;

	/**
	 * Will be called when text geometry is generated.
	 * Override it to customize text formatting in the final geometry, without affecting the Text property.
	 * Use GetFormattedText() to retrieve a FText with the result of this formatting.
	 */
	virtual void FormatText(FText& InOutText) const;

	/** Called when TextRendererClass is changed */
	void OnTextRendererClassChanged();

	/** Called when Text is changed */
	void OnTextChanged();

	/** Called when font options are changed */
	void OnFontPropertiesChanged();

	/** Plan update task on next tick */
	void ScheduleTextUpdateNextTick();

	/** The renderer class to use to create the text geometry */
	UPROPERTY(EditAnywhere, Setter, Getter, Category="Text", NoClear, meta=(ShowDisplayNames, AllowPrivateAccess="true"))
	TSubclassOf<UText3DRendererBase> TextRendererClass;

	/** The text to generate a 3d mesh */
	UPROPERTY(EditAnywhere, Getter, Setter, Category = "Text", meta = (MultiLine = true, AllowPrivateAccess = "true"))
	FText Text;

	/** Original text formatted */
	UPROPERTY(Transient)
	TOptional<FText> FormattedText;

	/** Text font defines the style of rendered characters */
	UPROPERTY(EditAnywhere, Getter, Setter, Category = "Text", meta = (AdvancedFontPicker, AllowPrivateAccess = "true"))
	TObjectPtr<UFont> Font;

	/** Text font face, subset within font like bold, italic, regular */
	UPROPERTY(EditAnywhere, Getter, Setter, Category = "Text", meta = (AllowPrivateAccess = "true", GetOptions="GetTypefaceNames"))
	FName Typeface;

	/** Whether to force upper case for text */
	UPROPERTY(EditAnywhere, Getter = "GetEnforceUpperCase", Setter = "SetEnforceUpperCase", Category = "Text", meta = (AllowPrivateAccess="true"))
	bool bEnforceUpperCase = false;

	UPROPERTY(VisibleInstanceOnly, Instanced, Category="Layout", meta=(AllowPrivateAccess="true"))
	TObjectPtr<UText3DLayoutExtensionBase> LayoutExtension;

	UPROPERTY(VisibleInstanceOnly, Instanced, Category="Geometry", meta=(AllowPrivateAccess="true"))
	TObjectPtr<UText3DGeometryExtensionBase> GeometryExtension;

	UPROPERTY(VisibleInstanceOnly, Instanced, Category="Material", meta=(AllowPrivateAccess="true"))
	TObjectPtr<UText3DMaterialExtensionBase> MaterialExtension;

	UPROPERTY(VisibleInstanceOnly, Instanced, Category="Rendering", meta=(AllowPrivateAccess="true"))
	TObjectPtr<UText3DRenderingExtensionBase> RenderingExtension;

	UPROPERTY(EditInstanceOnly, Instanced, Category="Transform", meta=(AllowPrivateAccess="true"))
	TArray<TObjectPtr<UText3DTransformExtensionBase>> TransformExtensions;

private:
	/** Active renderer in charge of generating text geometry */
	UPROPERTY()
	TObjectPtr<UText3DRendererBase> TextRenderer;

	UPROPERTY(BlueprintAssignable, Category = Events, meta = (AllowPrivateAccess = "true", DisplayName = "On Text Generated"))
	FTextGenerated TextGeneratedDelegate;

	FTextGeneratedNative TextGeneratedNativeDelegate;

	/** Called before text is updated */
	FTextUpdated TextPreUpdateDelegate;

	/** Called after text is updated */
	FTextUpdated TextPostUpdateDelegate;

	/** Flagged as true when text is being updated */
	std::atomic<bool> bIsUpdatingText;

	/** Used to determine and selectively perform the the type of rebuild requested. */
	EText3DRendererFlags UpdateFlags = EText3DRendererFlags::All;

	/** Text statistics cached since last text generation */
	FText3DStatistics Statistics;

	/** Planned update requested */
	FTSTicker::FDelegateHandle TextUpdateHandle;

	void RebuildInternal(bool bCleanCache = false);

	void ClearUpdateFlags();

	bool IsTypefaceAvailable(FName InTypeface) const;
	TArray<FTypefaceEntry> GetAvailableTypefaces() const;
	void RefreshTypeface();

	void UpdateStatistics();

#if WITH_EDITORONLY_DATA
	UE_DEPRECATED(5.6, "Use Material Extension instead")
	UPROPERTY()
	TObjectPtr<UMaterialInterface> FrontMaterial_DEPRECATED;

	UE_DEPRECATED(5.6, "Use Material Extension instead")
	UPROPERTY()
	TObjectPtr<UMaterialInterface> BevelMaterial_DEPRECATED;

	UE_DEPRECATED(5.6, "Use Material Extension instead")
	UPROPERTY()
	TObjectPtr<UMaterialInterface> ExtrudeMaterial_DEPRECATED;

	UE_DEPRECATED(5.6, "Use Material Extension instead")
	UPROPERTY()
	TObjectPtr<UMaterialInterface> BackMaterial_DEPRECATED;
	
	UE_DEPRECATED(5.6, "Use Geometry Extension instead")
	UPROPERTY()
	float Extrude_DEPRECATED = 5.0f;

	UE_DEPRECATED(5.6, "Use Geometry Extension instead")
	UPROPERTY()
	float Bevel_DEPRECATED = 0.0f;

	UE_DEPRECATED(5.6, "Use Geometry Extension instead")
	UPROPERTY()
	EText3DBevelType BevelType_DEPRECATED = EText3DBevelType::Convex;
		
	UE_DEPRECATED(5.6, "Use Geometry Extension instead")
	UPROPERTY()
	int32 BevelSegments_DEPRECATED = 8;

	UE_DEPRECATED(5.6, "Use Geometry Extension instead")
	UPROPERTY()
	bool bOutline_DEPRECATED = false;

	UE_DEPRECATED(5.6, "Use Geometry Extension instead")
	UPROPERTY()
	float OutlineExpand_DEPRECATED = 0.5f;

	UE_DEPRECATED(5.6, "Use Layout Extension instead")
	UPROPERTY()
	EText3DHorizontalTextAlignment HorizontalAlignment_DEPRECATED = EText3DHorizontalTextAlignment::Left;

	UE_DEPRECATED(5.6, "Use Layout Extension instead")
	UPROPERTY()
	EText3DVerticalTextAlignment VerticalAlignment_DEPRECATED = EText3DVerticalTextAlignment::FirstLine;

	UE_DEPRECATED(5.6, "Use Layout Extension instead")
	UPROPERTY()
	float Kerning_DEPRECATED = 0.0f;

	UE_DEPRECATED(5.6, "Use Layout Extension instead")
	UPROPERTY()
	float LineSpacing_DEPRECATED = 0.0f;

	UE_DEPRECATED(5.6, "Use Layout Extension instead")
	UPROPERTY()
	float WordSpacing_DEPRECATED = 0.0f;

	UE_DEPRECATED(5.6, "Use Layout Extension instead")
	UPROPERTY()
	bool bHasMaxWidth_DEPRECATED = false;

	UE_DEPRECATED(5.6, "Use Layout Extension instead")
	UPROPERTY()
	float MaxWidth_DEPRECATED = 500.f;

	UE_DEPRECATED(5.6, "Use Layout Extension instead")
	UPROPERTY()
	bool bHasMaxHeight_DEPRECATED = false;

	UE_DEPRECATED(5.6, "Use Layout Extension instead")
	UPROPERTY()
	EText3DMaxWidthHandling MaxWidthHandling_DEPRECATED = EText3DMaxWidthHandling::Scale;
	
	UE_DEPRECATED(5.6, "Use Layout Extension instead")
	UPROPERTY()
	float MaxHeight_DEPRECATED = 500.0f;

	UE_DEPRECATED(5.6, "Use Layout Extension instead")
	UPROPERTY()
	bool bScaleProportionally_DEPRECATED = true;
	
	UE_DEPRECATED(5.6, "Use Rendering Extension instead")
	UPROPERTY()
	bool bCastShadow_DEPRECATED = true;
#endif
};
