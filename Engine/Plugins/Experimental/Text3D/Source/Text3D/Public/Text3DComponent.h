// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Components/SceneComponent.h"
#include "Text3DTypes.h"
#include "UObject/ObjectMacros.h"
#include "Text3DComponent.generated.h"

class FTextLayout;
class ITextLayoutMarshaller;
class UFont;
class UMaterialInterface;
class UText3DRendererBase;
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

	/** Get whether to allow automatic refresh/mesh generation */
	bool RefreshesOnChange() const
	{
		return bRefreshOnChange;
	}

	/** Set whether to allow automatic refresh/mesh generation */
	void SetRefreshOnChange(const bool Value);

	/** Get the text value and signal the primitives to be rebuilt */
	const FText& GetText() const
	{
		return Text;
	}

	/** Set the text value and signal the primitives to be rebuilt */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetText(const FText& Value);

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

	/** Get whether an outline is applied. */
	bool HasOutline() const
	{
		return bOutline;
	}

	/** Set whether an outline is applied. */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetHasOutline(const bool bValue);

	/** Get the outline width. */
	float GetOutlineExpand() const
	{
		return OutlineExpand;
	}

	/** Set the outline width. */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetOutlineExpand(const float Value);

	/** Get the text extrusion size and signal the primitives to be rebuilt */
	float GetExtrude() const
	{
		return Extrude;
	}

	/** Set the text extrusion size and signal the primitives to be rebuilt */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetExtrude(const float Value);

	/** Get the 3d bevel value */
	float GetBevel() const
	{
		return Bevel;
	}

	/** Set the 3d bevel value */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetBevel(const float Value);

	/** Get the 3d bevel type */
	EText3DBevelType GetBevelType() const
	{
		return BevelType;
	}

	/** Set the 3d bevel type */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetBevelType(const EText3DBevelType Value);

	/** Get the amount of segments that will be used to tessellate the Bevel */
	int32 GetBevelSegments() const
	{
		return BevelSegments;
	}

	/** Set the amount of segments that will be used to tessellate the Bevel */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetBevelSegments(const int32 Value);

	/** Get the text front material */
	UMaterialInterface* GetFrontMaterial() const
	{
		return FrontMaterial;
	}

	/** Set the text front material */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetFrontMaterial(UMaterialInterface* Value);

	/** Get the text bevel material */
	UMaterialInterface* GetBevelMaterial() const
	{
		return BevelMaterial;
	}

	/** Set the text bevel material */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetBevelMaterial(UMaterialInterface* Value);

	/** Get the text extrude material */
	UMaterialInterface* GetExtrudeMaterial() const
	{
		return ExtrudeMaterial;
	}

	/** Set the text extrude material */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetExtrudeMaterial(UMaterialInterface* Value);

	/** Get the text back material */
	UMaterialInterface* GetBackMaterial() const
	{
		return BackMaterial;
	}

	/** Set the text back material */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetBackMaterial(UMaterialInterface* Value);

	/** Get the kerning value and signal the primitives to be rebuilt */
	float GetKerning() const
	{
		return Kerning;
	}

	/** Set the kerning value and signal the primitives to be rebuilt */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetKerning(const float Value);

	/** Get the line spacing value and signal the primitives to be rebuilt */
	float GetLineSpacing() const
	{
		return LineSpacing;
	}

	/** Set the line spacing value and signal the primitives to be rebuilt */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetLineSpacing(const float Value);

	/** Get the word spacing value and signal the primitives to be rebuilt */
	float GetWordSpacing() const
	{
		return WordSpacing;
	}

	/** Set the word spacing value and signal the primitives to be rebuilt */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetWordSpacing(const float Value);

	/** Get the horizontal alignment value and signal the primitives to be rebuilt */
	EText3DHorizontalTextAlignment GetHorizontalAlignment() const
	{
		return HorizontalAlignment;
	}

	/** Set the horizontal alignment value and signal the primitives to be rebuilt */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetHorizontalAlignment(const EText3DHorizontalTextAlignment value);

	/** Get the vertical alignment and signal the primitives to be rebuilt */
	EText3DVerticalTextAlignment GetVerticalAlignment() const
	{
		return VerticalAlignment;
	}

	/** Set the vertical alignment and signal the primitives to be rebuilt */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetVerticalAlignment(const EText3DVerticalTextAlignment value);

	/** Whether a maximum width is specified */
	bool HasMaxWidth() const
	{
		return bHasMaxWidth;
	}

	/** Enable / Disable a Maximum Width */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetHasMaxWidth(const bool Value);

	/** Get the Maximum Width - If width is larger, mesh will scale down to fit MaxWidth value */
	float GetMaxWidth() const
	{
		return MaxWidth;
	}

	/** Set the Maximum Width - If width is larger, mesh will scale down to fit MaxWidth value */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetMaxWidth(const float Value);

	/** Get the Maximum Width Handling - Whether to wrap before scaling when the text size reaches the max width */
	EText3DMaxWidthHandling GetMaxWidthHandling() const
	{
		return MaxWidthHandling;
	}

	/** Set the Maximum Width Handling - Whether to wrap before scaling when the text size reaches the max width */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetMaxWidthHandling(const EText3DMaxWidthHandling Value);

	/** Whether a maximum height is specified */
	bool HasMaxHeight() const
	{
		return bHasMaxHeight;
	}

	/** Enable / Disable a Maximum Height */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetHasMaxHeight(const bool Value);

	/** Get the Maximum Height - If height is larger, mesh will scale down to fit MaxHeight value */
	float GetMaxHeight() const
	{
		return MaxHeight;
	}

	/** Set the Maximum Height - If height is larger, mesh will scale down to fit MaxHeight value */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetMaxHeight(const float Value);

	/** Get if the mesh should scale proportionally when Max Width/Height is set */
	bool ScalesProportionally() const
	{
		return bScaleProportionally;
	}

	/** Set if the mesh should scale proportionally when Max Width/Height is set */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetScaleProportionally(const bool Value);

	/** Freeze mesh rebuild, to avoid unnecessary mesh rebuilds when setting a few properties together */
	bool IsFrozen() const
	{
		return bFreezeBuild;
	}

	/** Freeze mesh rebuild, to avoid unnecessary mesh rebuilds when setting a few properties together */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetFreeze(const bool bFreeze);

	/** Get the value of CastShadow. */
	bool CastsShadow() const
	{
		return bCastShadow;
	}

	/** Set the value of CastShadow. */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void SetCastShadow(bool NewCastShadow);

	/** Get whole text rendered bounds */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	void GetBounds(FVector& Origin, FVector& BoxExtent);

	/** Gets the scale of actual text geometry, taking into account MaxWidth and MaxHeight constraints. This function will NOT return the component scale*/
	UFUNCTION(BlueprintCallable, Category = "Rendering|Components|Text3D")
	FVector GetTextScale();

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

	/** Manually update the geometry, ignoring RefreshOnChange (but still accounting for the Freeze flag) */
	void Rebuild();

	const FText3DStatistics& GetStatistics() const
	{
		return Statistics;
	}

	void MarkForLayoutUpdate();

	FVector GetLineLocation(int32 LineIndex) const;
	UMaterialInterface* GetMaterial(const EText3DGroupType Type) const;
	TSharedPtr<FText3DShapedGlyphText> GetShapedText() const;
	uint32 GetTypeFaceIndex() const;

	UText3DRendererBase* GetTextRenderer() const;

protected:
	//~ Begin UActorComponent
	virtual void OnComponentCreated() override;
	virtual void OnComponentDestroyed(bool bInDestroyingHierarchy) override;
	virtual void OnRegister() override;
	virtual void OnUnregister() override;
	//~ End UActorComponent
	
	//~ Begin UObject
	virtual void PostLoad() override;
	virtual void PostEditImport() override;
	virtual void PostDuplicate(EDuplicateMode::Type InDuplicateMode) override;
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	virtual void PostTransacted(const FTransactionObjectEvent& TransactionEvent) override;
#endif
	//~ End UObject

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
	virtual void FormatText(FText& InOutText) const {}

	/** Clears all generated components and meshes from this component. */
	void ClearTextMesh();

	/** Can be used to force an internal geometry and/or layout rebuild */
	void TriggerInternalRebuild(const EText3DModifyFlags InModifyFlags);

	/** Called when TextRendererClass is changed */
	void OnTextRendererClassChanged();

	/** Called when Text is changed */
	void OnTextChanged();

	/** Called when font options are changed */
	void OnFontPropertiesChanged();

	/** Called when geometry options are changed */
	void OnGeometryPropertiesChanged();

	/** Called when layout options are changed */
	void OnLayoutPropertiesChanged();

	/** Called when layout handling options are changed */
	void OnLayoutHandlingPropertiesChanged();

	/** Called when visibility options are changed */
	void OnVisibilityPropertiesChanged();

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
	UPROPERTY(EditAnywhere, Getter, Setter, Category = "Text", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UFont> Font;

	/** Text font face, subset within font like bold, italic, regular */
	UPROPERTY(EditAnywhere, Getter, Setter, Category = "Text", meta = (AllowPrivateAccess = "true", GetOptions="GetTypefaceNames"))
	FName Typeface;

	/** Whether to allow automatic refresh/mesh generation */
	UPROPERTY(EditAnywhere, Getter = "RefreshesOnChange", Setter = "SetRefreshOnChange", Category = "Text", AdvancedDisplay, meta = (AllowPrivateAccess = "true"))
	bool bRefreshOnChange = true;

	/** Size of the extrude */
	UPROPERTY(EditAnywhere, Getter, Setter, Category = "Geometry", meta = (ClampMin = 0, AllowPrivateAccess = "true"))
	float Extrude = 5.0f;

	/** Size of bevel */
	UPROPERTY(EditAnywhere, Getter, Setter, Category = "Geometry", meta = (EditCondition = "!bOutline && Extrude > 0", ClampMin = 0, AllowPrivateAccess = "true"))
	float Bevel = 0.0f;

	/** Bevel Type */
	UPROPERTY(EditAnywhere, Getter, Setter, Category = "Geometry", meta = (EditCondition = "!bOutline && Extrude > 0", AllowPrivateAccess = "true"))
	EText3DBevelType BevelType = EText3DBevelType::Convex;

	/** Bevel Segments (Defines the amount of tesselation for the bevel part) */
	UPROPERTY(EditAnywhere, Getter, Setter, Category = "Geometry", meta = (EditCondition = "!bOutline && Extrude > 0", ClampMin = 1, ClampMax = 15, AllowPrivateAccess = "true"))
	int32 BevelSegments = 8;

	/** Generate Outline */
	UPROPERTY(EditAnywhere, Getter = "HasOutline", Setter = "SetHasOutline", Category = "Geometry", meta = (AllowPrivateAccess = "true"))
	bool bOutline = false;

	/** Outline expand/offset amount */
	UPROPERTY(EditAnywhere, Getter, Setter, Category = "Geometry", meta = (EditCondition = "bOutline", AllowPrivateAccess = "true"))
	float OutlineExpand = 0.5f;

	/** Material for the front part */
	UPROPERTY(EditAnywhere, Getter, Setter, Category = "Materials", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UMaterialInterface> FrontMaterial;

	/** Material for the bevel part */
	UPROPERTY(EditAnywhere, Getter, Setter, Category = "Materials", meta = (EditCondition = "!bOutline && Extrude > 0 && Bevel > 0", EditConditionHides, AllowPrivateAccess = "true"))
	TObjectPtr<UMaterialInterface> BevelMaterial;

	/** Material for the extruded part */
	UPROPERTY(EditAnywhere, Getter, Setter, Category = "Materials", meta = (EditCondition = "Extrude > 0", EditConditionHides, AllowPrivateAccess = "true"))
	TObjectPtr<UMaterialInterface> ExtrudeMaterial;

	/** Material for the back part */
	UPROPERTY(EditAnywhere, Getter, Setter, Category = "Materials", meta = (EditCondition = "Extrude > 0", EditConditionHides, AllowPrivateAccess = "true"))
	TObjectPtr<UMaterialInterface> BackMaterial;

	/** Horizontal text alignment */
	UPROPERTY(EditAnywhere, Getter, Setter, Category = "Layout", meta = (AllowPrivateAccess = "true"))
	EText3DHorizontalTextAlignment HorizontalAlignment = EText3DHorizontalTextAlignment::Left;

	/** Vertical text alignment */
	UPROPERTY(EditAnywhere, Getter, Setter, Category = "Layout", meta = (AllowPrivateAccess = "true"))
	EText3DVerticalTextAlignment VerticalAlignment = EText3DVerticalTextAlignment::FirstLine;

	/** Text kerning */
	UPROPERTY(EditAnywhere, Getter, Setter, Category = "Layout", meta = (AllowPrivateAccess = "true"))
	float Kerning = 0.0f;

	/** Extra line spacing */
	UPROPERTY(EditAnywhere, Getter, Setter, Category = "Layout", meta = (AllowPrivateAccess = "true"))
	float LineSpacing = 0.0f;

	/** Extra word spacing */
	UPROPERTY(EditAnywhere, Setter, Category = "Layout", meta = (AllowPrivateAccess = "true"))
	float WordSpacing = 0.0f;

	/** Enables a maximum width to the 3D Text */
	UPROPERTY(EditAnywhere, Getter = "HasMaxWidth", Setter = "SetHasMaxWidth", Category = "Layout", meta = (InlineEditConditionToggle, AllowPrivateAccess = "true"))
	bool bHasMaxWidth = false;

	/** Sets a maximum width to the 3D Text */
	UPROPERTY(EditAnywhere, Getter, Setter, Category = "Layout", meta = (EditCondition = "bHasMaxWidth", ClampMin = 1, AllowPrivateAccess = "true"))
	float MaxWidth = 500.f;

	/** Enables a maximum height to the 3D Text */
	UPROPERTY(EditAnywhere, Getter = "HasMaxHeight", Setter = "SetHasMaxHeight", Category = "Layout", meta = (InlineEditConditionToggle, AllowPrivateAccess = "true"))
	bool bHasMaxHeight = false;

	/** Dictates how to handle the text if it exceeds the max width */
	UPROPERTY(EditAnywhere, Getter, Setter, Category = "Layout", meta = (HideEditConditionToggle, EditCondition="bHasMaxWidth", AllowPrivateAccess = "true"))
	EText3DMaxWidthHandling MaxWidthHandling;

	/** Sets a maximum height to the 3D Text */
	UPROPERTY(EditAnywhere, Getter, Setter, Category = "Layout", meta = (EditCondition = "bHasMaxHeight", ClampMin = 1, AllowPrivateAccess = "true"))
	float MaxHeight = 500.0f;

	/** Should the mesh scale proportionally when Max Width/Height is set */
	UPROPERTY(EditAnywhere, Getter = "ScalesProportionally", Setter = "SetScaleProportionally", Category = "Layout", meta = (AllowPrivateAccess = "true"))
	bool bScaleProportionally = true;

	// Lighting flags

	/** Controls whether the text glyphs should cast a shadow or not. */
	UPROPERTY(EditAnywhere, Getter = "CastsShadow", Setter = "SetCastShadow", Category = "Lighting", meta = (AllowPrivateAccess = "true"))
	bool bCastShadow = true;

private:
	/** Active renderer in charge of generating text geometry */
	UPROPERTY()
	TObjectPtr<UText3DRendererBase> TextRenderer;

	UPROPERTY(BlueprintAssignable, Category = Events, meta = (AllowPrivateAccess = "true", DisplayName = "On Text Generated"))
	FTextGenerated TextGeneratedDelegate;

	FTextGeneratedNative TextGeneratedNativeDelegate;

	/** Flagged as true when the text mesh is being built. */
	std::atomic<bool> bIsBuilding;

	/** No mesh or layout rebuilds occur while this flag is true, allowing the user to set numerous properties before rebuilding. */
	bool bFreezeBuild = false;

	/** Used to determine and selectively perform the the type of rebuild requested. */
	EText3DModifyFlags ModifyFlags = EText3DModifyFlags::All;

	/** Additional scale to apply to the text. */
	FVector TextScale = FVector::ZeroVector;

	/** Caches the last result of ShapedText, to allow faster updates of layout changes. */
	TSharedPtr<FText3DShapedGlyphText> ShapedText;

	/** Stores the text layout calculated by the TextLayoutMarshaller. */
	TSharedPtr<FTextLayout> TextLayout;

	/** Determines how text is laid out, ie. parsing line breaks. */
	TSharedPtr<ITextLayoutMarshaller> TextLayoutMarshaller;

	/** Text statistics cached since last text generation */
	FText3DStatistics Statistics;

	/** Slot based Material accessors. */
	void SetMaterial(const EText3DGroupType Type, UMaterialInterface* Material);
	void OnMaterialChanged();

	float GetMaxBevel() const;

	/** Selective build functionality (geometry, only layout, etc.) */
	void UpdateTransforms();
	void RebuildInternal(const bool& bIsAutoUpdate = true, const bool& bCleanCache = false);
	void BuildTextMesh(const bool& bCleanCache = false);
	void BuildTextMeshInternal(const bool& bCleanCache);

	/** Layout functionality. */
	float GetTextHeight() const;
	void CalculateTextScale();

	/** Convenience functions to set and query ModifyFlags. */
	bool NeedsMeshRebuild() const;
	bool NeedsLayoutUpdate() const;
	void MarkForGeometryUpdate();
	void ClearUpdateFlags();

	bool IsTypefaceAvailable(FName InTypeface) const;
	TArray<FTypefaceEntry> GetAvailableTypefaces() const;
	void RefreshTypeface();

	void UpdateStatistics();
};