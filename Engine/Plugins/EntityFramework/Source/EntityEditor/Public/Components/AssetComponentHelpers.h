// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/SubclassOf.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/TopLevelAssetPath.h"
#include "VerseClassTypeRegistry.h"

#include "AssetComponentHelpers.generated.h"

class UClass;
class UObject;
struct FAssetData;

namespace verse
{
	class component;
}

/** Defines type specific utility methods for displaying and editing asset component types. */
class IAssetComponentEditorUtilities
{
public:
	/** Gets the asset path from an asset component instance. */
	virtual FTopLevelAssetPath GetAssetPathFromComponent(TNotNull<const verse::component*> InComponent) const = 0;

	/** Gets the asset object referenced by an asset component instance, or nullptr when it cannot be resolved. */
	virtual UObject* GetAssetObjectFromComponent(TNotNull<const verse::component*> InComponent) const = 0;

	/** Gets the asset path from a derived asset component child class */
	virtual FTopLevelAssetPath GetAssetPathFromComponentChildClass(const TSubclassOf<verse::component> InComponentClass) const = 0;

	virtual bool ShouldDisplayThumbnail() const = 0;

	/** Gets the name of the property on the component object which represents the asset reference. */
	virtual FName GetAssetPropertyName() const = 0;

	/* Returns true if the utility supports child asset classes */
	virtual bool SupportsAssetChildClasses() const = 0;

	/** Returns true if the dropped or Content Browser selected assets can be converted into an asset handled by this component type (e.g. sound waves wrapped into a MetaSound preset). */
	virtual bool CanConvertDroppedAssets(TConstArrayView<FAssetData> InAssets) const = 0;

	/**
	 * Converts dropped assets accepted by CanConvertDroppedAssets into an asset handled by this component type, possibly prompting the user,
	 * and invokes InOnConverted with the resulting asset. InDefaultPackagePath is the folder the converted asset is created in unless the user picks another;
	 * when empty, the implementation picks a default (typically the first source asset's folder).
	 * InOnConverted is not invoked when the user cancels or the conversion fails.
	 */
	virtual void ConvertDroppedAssets(TConstArrayView<FAssetData> InAssets, const FString& InDefaultPackagePath, TFunction<void(const FAssetData&)> InOnConverted) const = 0;

	/**
	 * Prompts for conversion options (e.g. the preset base menu) at the invoking click, then converts the assets supplied by InPickAssets into an asset
	 * handled by this component type and invokes InOnConverted with the result. InPickAssets may prompt in turn (e.g. a modal asset picker) and returns
	 * assets accepted by CanConvertDroppedAssets, or an empty array to cancel. InDefaultPackagePath is used as in ConvertDroppedAssets.
	 * InOnConverted is not invoked when the user cancels or the conversion fails.
	 */
	virtual void ConvertPickedAssets(TFunction<TArray<FAssetData>()> InPickAssets, const FString& InDefaultPackagePath, TFunction<void(const FAssetData&)> InOnConverted) const = 0;

	/** Returns the asset classes ConvertDroppedAssets and ConvertPickedAssets accept as conversion sources, or an empty array when the component type supports no conversion. */
	virtual TArray<UClass*> GetConvertibleAssetClasses() const = 0;

	virtual ~IAssetComponentEditorUtilities() { }
};

class FAssetComponentEditorUtilities : public IAssetComponentEditorUtilities
{
public:
	ENTITYEDITOR_API virtual FTopLevelAssetPath GetAssetPathFromComponentChildClass(const TSubclassOf<verse::component> InComponentClass) const override;
	virtual UObject* GetAssetObjectFromComponent(TNotNull<const verse::component*> InComponent) const override { return nullptr; }
	virtual bool ShouldDisplayThumbnail() const override { return false; }
	virtual FName GetAssetPropertyName() const override { return NAME_None; }
	virtual bool SupportsAssetChildClasses() const override { return false; }
	virtual bool CanConvertDroppedAssets(TConstArrayView<FAssetData> InAssets) const override { return false; }
	virtual void ConvertDroppedAssets(TConstArrayView<FAssetData> InAssets, const FString& InDefaultPackagePath, TFunction<void(const FAssetData&)> InOnConverted) const override { }
	virtual void ConvertPickedAssets(TFunction<TArray<FAssetData>()> InPickAssets, const FString& InDefaultPackagePath, TFunction<void(const FAssetData&)> InOnConverted) const override { }
	virtual TArray<UClass*> GetConvertibleAssetClasses() const override { return {}; }
};

/**
 * A kind of asset that enters the Scene Graph through a component class Verse generates for each asset of that kind.
 * Verse can still skip an asset: the project's Verse asset settings can rule out a whole kind, and an asset's own settings
 * can rule it out, as a material gets a decal component only when its domain is Deferred Decal.
 */
USTRUCT(BlueprintType, MinimalAPI)
struct FAssetComponentType
{
	GENERATED_BODY()

	/** The base class the generated component classes derive from. It has no asset, so attach a generated class instead. */
	UPROPERTY(BlueprintReadOnly, Category = "AssetComponent")
	FSoftClassPath BaseComponentClass;

	/** The asset classes that get a generated component class. */
	UPROPERTY(BlueprintReadOnly, Category = "AssetComponent")
	TArray<FSoftClassPath> AssetClasses;

	/** True when the editor also matches assets of any subclass of AssetClasses to their generated class. An abstract asset class, such as MaterialInterface, stands for its subclasses either way. */
	UPROPERTY(BlueprintReadOnly, Category = "AssetComponent")
	bool bIncludesAssetSubclasses = false;

	/** Asset classes that get none: an asset of one must first be turned into an asset of one of AssetClasses. */
	UPROPERTY(BlueprintReadOnly, Category = "AssetComponent")
	TArray<FSoftClassPath> ConvertibleAssetClasses;
};

/** Defines utility methods for working with asset components and asset component classes */
class FAssetComponentHelpers : public TSharedFromThis<FAssetComponentHelpers>
{
public:
	/** Returns one entry per registered asset component base class whose classes are loaded, with every asset class registered for it. Empty while asset component support is disabled. */
	ENTITYEDITOR_API static TArray<FAssetComponentType> GetAssetComponentTypes();

	ENTITYEDITOR_API void RegisterEditorUtilities(const TSubclassOf<verse::component> InComponentClass, TNotNull<const UClass*> InAssetClass, TSharedRef<IAssetComponentEditorUtilities> InEditorUtilities);

	ENTITYEDITOR_API void UnregisterEditorUtilities(const FTopLevelAssetPath& InComponentClassPath);

	/** Unregisters a single asset class from the supplied asset component base class, leaving the other asset classes registered by other modules untouched. */
	ENTITYEDITOR_API void UnregisterEditorUtilities(const FTopLevelAssetPath& InComponentClassPath, const FTopLevelAssetPath& InAssetClassPath);

	/** Returns true if the supplied class is a base class for asset components. */
	ENTITYEDITOR_API static bool IsAssetComponentBaseClass(TNotNull<const UClass*> InClass);

	/** Returns true if the supplied component class is derived from a base class for asset components, but isn't a base asset component class itself. */
	ENTITYEDITOR_API static bool IsAssetComponentChildClass(const TSubclassOf<verse::component> InComponentClass);

	/** Returns true if the supplied component's class is an asset component child class. */
	ENTITYEDITOR_API static bool IsAssetComponent(TNotNull<const verse::component*> InComponent);

	/** Returns true if the supplied class is an asset class which is handled by an asset component. */
	ENTITYEDITOR_API static bool IsAssetComponentAssetClass(TNotNull<const UClass*> InAssetClass);

	/** Returns true if the supplied class path refers an asset class which is handled by an asset component. */
	ENTITYEDITOR_API static bool IsAssetComponentAssetClassPath(const FTopLevelAssetPath& InAssetClassPath);

	/** Returns true if the supplied asset component base class should show a thumbnail when shown in the UI. */
	static bool ShouldAssetComponentBaseClassShowThumbnail(const TSubclassOf<verse::component> InComponentClass);

	/** Returns the base asset component class if the supplied class is an asset component type, otherwise returns nullptr. */
	ENTITYEDITOR_API static UClass* GetAssetComponentBaseClass(const TSubclassOf<verse::component> InComponentClass);

	/** Returns the base asset component class if the supplied component is an asset component, otherwise returns nullptr. */
	static UClass* GetAssetComponentBaseClass(TNotNull<const verse::component*> InComponent);

	/** Returns the asset classes that are handled by the supplied asset component base class if it exists, otherwise returns en empty array. */
	ENTITYEDITOR_API static TArray<UClass*> GetAssetClassesForAssetComponentBaseClass(const TSubclassOf<verse::component> InAssetComponentBaseClass);

	/** Returns the first asset class that is handled by the supplied asset component base class if it exists, otherwise returns nullptr. */
	ENTITYEDITOR_API static UClass* GetFirstAssetClassForAssetComponentBaseClass(const TSubclassOf<verse::component> InAssetComponentBaseClass);

	/** Returns the name of the property which represents the asset path referenced by the asset component. */
	static FName GetAssetPropertyNameFromAssetComponentBaseClass(const TSubclassOf<verse::component> InAssetComponentBaseClass);

	/** Returns the asset component base class which handles the asset class which is referenced by the supplied asset class path. */
	static TSubclassOf<verse::component> GetAssetComponentBaseClassForAssetClassPath(const FTopLevelAssetPath& InAssetClassPath);

	/** Returns the asset path for the asset represented by the supplied asset component instance. */
	ENTITYEDITOR_API static FTopLevelAssetPath GetAssetPathFromComponent(TNotNull<const verse::component*> InComponent);

	/** Returns the asset object represented by the supplied asset component instance. */
	ENTITYEDITOR_API static UObject* GetAssetObjectFromComponent(TNotNull<const verse::component*> InComponent);

	/** Checks the available asset component classes for a component that references the asset represented by the supplied asset data. */
	ENTITYEDITOR_API static TSubclassOf<verse::component> FindAssetComponentChildClassForAssetData(const FAssetData& InAssetData);

	/** Checks the available asset component classes for a component that references the asset represented by the supplied asset path. */
	ENTITYEDITOR_API static TSubclassOf<verse::component> FindAssetComponentChildClassForAssetPath(const FTopLevelAssetPath& InAssetPath);

	/** Returns the component's own class when it is a base asset component class, otherwise walks up to find one. */
	ENTITYEDITOR_API static UClass* ResolveAssetComponentBaseClass(TNotNull<const verse::component*> InComponent);

	/**
	 * Returns the asset component base class whose editor utilities can convert the supplied assets into an asset they handle, otherwise returns nullptr.
	 * Assets an asset component already handles directly are never treated as convertible.
	 */
	ENTITYEDITOR_API static TSubclassOf<verse::component> FindAssetComponentBaseClassForConvertibleAssets(TConstArrayView<FAssetData> InAssets);

	/** Returns the asset classes accepted as conversion sources by the editor utilities of the given asset component base class (see IAssetComponentEditorUtilities::GetConvertibleAssetClasses). */
	ENTITYEDITOR_API static TArray<UClass*> GetConvertibleAssetClassesForAssetComponentBaseClass(TNotNull<const UClass*> InAssetComponentBaseClass);

	/** Returns the Content Browser selection filtered to assets the given asset component base class's editor utilities can convert, or an empty array when none qualify. */
	ENTITYEDITOR_API static TArray<FAssetData> GetConvertibleAssetsFromContentBrowserSelection(TNotNull<const UClass*> InAssetComponentBaseClass);

	/**
	 * Converts the supplied dropped or Content Browser selected assets through the editor utilities of the given asset component base class (see IAssetComponentEditorUtilities::ConvertDroppedAssets),
	 * then invokes InOnConverted with the converted asset and its generated component class once that class is listed. The conversion may rebuild Verse and reinstance
	 * entities, so callers must re-resolve any entity captured before the call. InOnConverted is not invoked when the user cancels, the conversion fails or no class is generated.
	 */
	ENTITYEDITOR_API static void ConvertDroppedAssets(const TSubclassOf<verse::component> InAssetComponentBaseClass, TConstArrayView<FAssetData> InAssets, const FString& InDefaultPackagePath, TFunction<void(const FAssetData& InConvertedAsset, TSubclassOf<verse::component> InAssetComponentClass)> InOnConverted);

	/**
	 * Prompts for conversion options through the editor utilities of the given asset component base class, then converts the assets supplied by InPickAssets
	 * (see IAssetComponentEditorUtilities::ConvertPickedAssets) and invokes InOnConverted with the converted asset and its generated component class once that
	 * class is listed. The conversion may rebuild Verse and reinstance entities, so callers must re-resolve any entity captured before the conversion.
	 * InOnConverted is not invoked when the user cancels, the conversion fails or no class is generated.
	 */
	ENTITYEDITOR_API static void ConvertPickedAssets(const TSubclassOf<verse::component> InAssetComponentBaseClass, TFunction<TArray<FAssetData>()> InPickAssets, const FString& InDefaultPackagePath, TFunction<void(const FAssetData& InConvertedAsset, TSubclassOf<verse::component> InAssetComponentClass)> InOnConverted);

private:
	struct FAssetComponentData
	{
		FTopLevelAssetPath AssetComponentBaseClassPath;
		TArray<FTopLevelAssetPath> AssetClassPaths;
		TSharedPtr<IAssetComponentEditorUtilities> EditorUtilities;

		TSubclassOf<verse::component> GetAssetComponentBaseClass() const;
		TArray<UClass*> GetAssetClasses() const;
		bool IsAssetChildClass(const FTopLevelAssetPath& InAssetPath) const;
	};

private:
	static FAssetComponentHelpers& GetInstance();

	const FAssetComponentData* GetDataForAssetComponentBaseClass(const TSubclassOf<verse::component> AssetComponentBaseClass) const;
	const FAssetComponentData* GetDataForAssetComponentBaseClassPath(const FTopLevelAssetPath& AssetComponentBaseClassPath) const;

	const FAssetComponentData* GetDataForAssetClass(TNotNull<const UClass*> AssetComponentBaseClass) const;
	const FAssetComponentData* GetDataForAssetClassPath(const FTopLevelAssetPath& AssetComponentBaseClassPath) const;
	FAssetComponentData* GetMutableDataForAssetClassPath(const FTopLevelAssetPath& AssetComponentBaseClassPath);

	/** Wraps a converted-asset callback so it resolves the generated component class first, waiting for the class list rebuild when needed. */
	static TFunction<void(const FAssetData&)> MakeClassResolvingOnConverted(const TSubclassOf<verse::component> InAssetComponentBaseClass, TFunction<void(const FAssetData& InConvertedAsset, TSubclassOf<verse::component> InAssetComponentClass)> InOnConverted);

	TSubclassOf<verse::component> GetAssetComponentChildClassForAssetPathFromCache(const FTopLevelAssetPath& InAssetPath) const;

	TSubclassOf<verse::component> FindAndCacheAssetComponentChildClassForAssetData(const FAssetData& InAssetData) const;

	const TArray<FVerseClassTypeEntry>& GetVerseClassList() const;

	void VerseClassListChanged() const;

private:
	static FAssetComponentHelpers* Instance;

	TArray<FAssetComponentData> RegisteredAssetComponentData;

	mutable const TArray<FVerseClassTypeEntry>* VerseClassListCache = nullptr;
	mutable TMap<FTopLevelAssetPath, FTopLevelAssetPath> AssetPathToClassPathCache;
};