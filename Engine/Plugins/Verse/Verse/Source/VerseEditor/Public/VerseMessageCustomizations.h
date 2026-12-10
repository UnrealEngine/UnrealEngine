// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IPropertyTypeCustomization.h"
#include "VerseString.h"
#include "Delegates/Delegate.h"
#include "Misc/Optional.h"
#include "uLang/Common/Text/UTF8String.h"

namespace ESelectInfo { enum Type : int; }
namespace ETextCommit { enum Type : int; }

class IPropertyHandle;
namespace verse
{
	class message;
}

/** Outcome of classifying whether an object terminates a Verse instance path. */
enum class EVerseInstancePathRoot : uint8
{
	/** The provider has no opinion about this object; fall back to the default logic. */
	Unhandled,
	/** The object is known not to be a root; keep iterating toward the outer chain. */
	NotRoot,
	/** The object is a path root; iteration should stop here. */
	Root,
};

/**
 * Extension point that teaches the Verse instance-path iterator how to traverse object types
 * it cannot know about directly (e.g. Scene Graph entities and components).
 *
 * VerseEditor walks an object's outer chain to compose a unique Verse path for a message, but
 * must not depend on higher-level systems such as the Entity framework. Those modules register
 * a provider so the iterator can step through their types without an upstream dependency.
 */
class IVerseInstanceMessagePathProvider
{
public:
	virtual ~IVerseInstanceMessagePathProvider() = default;

	/**
	 * Attempts to advance one level from InObject toward the path root.
	 * @param InObject The object currently being resolved.
	 * @param OutPropertyName Receives the name identifying InObject within its container.
	 * @param OutContainingObject Receives the container to continue iterating from.
	 * @return true if this provider handled InObject and filled the out-params; false to fall through.
	 */
	virtual bool TryAdvance(const UObject* InObject, FName& OutPropertyName, const UObject*& OutContainingObject) const = 0;

	/** Classifies whether InObject terminates the instance path. */
	virtual EVerseInstancePathRoot ClassifyRoot(const UObject* InObject) const = 0;
};

class FVerseMessageCustomization : public IPropertyTypeCustomization
{
public:

	/**
	 * Resolves the Verse path of the current project. Returns the project's Verse path, or an unset
	 * optional when there is no current project (callers fall back to an invalid-project placeholder).
	 *
	 * This indirection lets the customization compose message keys without depending on the project
	 * system. The owning editor (e.g. Valkyrie) registers the provider via RegisterGetCurrentProjectVersePath.
	 */
	DECLARE_DELEGATE_RetVal(TOptional<FString>, FGetCurrentProjectVersePath);

	/** Registers the provider used to resolve the current project's Verse path when composing message keys. */
	static VERSEEDITOR_API void RegisterGetCurrentProjectVersePath(const FGetCurrentProjectVersePath& InDelegate);

	/** Clears any previously registered current-project Verse path provider. */
	static VERSEEDITOR_API void UnregisterGetCurrentProjectVersePath();

	/**
	 * Registers a provider that extends instance-path iteration to object types VerseEditor does
	 * not depend on (e.g. the Entity framework). Multiple providers may be registered; the iterator
	 * consults each until one handles the object.
	 */
	static VERSEEDITOR_API void RegisterInstancePathProvider(const TSharedRef<IVerseInstanceMessagePathProvider>& InProvider);

	/** Removes a previously registered instance-path provider. */
	static VERSEEDITOR_API void UnregisterInstancePathProvider(const TSharedRef<IVerseInstanceMessagePathProvider>& InProvider);

	static TSharedRef<IPropertyTypeCustomization> MakeInstance();

	FVerseMessageCustomization();

	// IPropertyTypeCustomization implementation
	virtual void CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils) override;
	virtual void CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils) override {}
	// IPropertyTypeCustomization implementation

private:
	void CalculateUniqueMessagePathKey();
	bool ShouldUseMessageSelector() const;
	void OnSelectNewMessage(verse::message* InNewMessage, ESelectInfo::Type SelectType);
	void OnTextCommitted(const FText& NewText, ETextCommit::Type CommitInfo);
	FText GetValueAsText() const;
	bool IsReadOnly() const;

	static TOptional<uLang::CUTF8String> GetVerseClassPathString(const UObject* Object);
	static FText GetValueTooltip(TSharedPtr<IPropertyHandle> PropertyHandle);

	TWeakPtr<IPropertyUtilities> PropertyUtils;
	TSharedPtr<IPropertyHandle> VerseMessagePropertyHandle;
	FName VerseKeyPropertyName;
	FName VerseDefaultTextPropertyName;
	FName VerseSubstitutionsPropertyName;

	/** Provider used to resolve the current project's Verse path without depending on the project system directly. */
	static FGetCurrentProjectVersePath GetCurrentProjectVersePathDelegate;

	UObject* SelectedObject = nullptr;
	TArray<verse::message*> SelectableMessages;

	/** Cached flag as we would like multi-line text widgets to be slightly larger */
	bool bIsMultiLine = false;

	/** The maximum length of the value that can be edited, or <=0 for unlimited */
	int32 MaxLength = 0;

	/** Precalculated unique key for a message would be owned by the object being edited. If they don't match, 
	 *  then we will probably replace the object with a new object */
	verse::string UniqueMessageKey; // empty means invalid path - eg. a message buried in an unsupported container
};

