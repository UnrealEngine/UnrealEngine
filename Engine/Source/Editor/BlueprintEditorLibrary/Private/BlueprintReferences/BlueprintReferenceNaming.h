// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Templates/Function.h"

class FField;
class FProperty;
class UBlueprint;
class UClass;
class UField;
class UFunction;
class UObject;
class UStruct;

namespace UE::BlueprintReferences
{
	/** The node classes a reference names with a leading word. None is a plain reference. */
	enum class EReferenceVerb : uint8
	{
		None,
		Set,
		Add,
		Remove,
		Clear,
		Message,
		Make,
		Break,
		SetMembers,
		Cast,
		CastClass,
		EnumLiteral,
		EnumCount,
		ForEach,
		Defaults,
		Subsystem,
		PcSubsystem,
		Switch,
		Select,

		/** Reads back every entry point. CreateEntryPoint takes the identity after it; CreateNodeFromReference refuses it. */
		Entry,
	};

	// The marks a reference is built from: a member follows its owner after the member separator, a family prefix and the parts of a
	// handler spelling are divided by the part separator, and an asset path begins with the asset path mark.
	inline constexpr const TCHAR* MemberSeparator = TEXT(".");
	inline constexpr TCHAR MemberSeparatorChar = TEXT('.');
	inline constexpr const TCHAR* PartSeparator = TEXT("|");
	inline constexpr TCHAR PartSeparatorChar = TEXT('|');
	inline constexpr const TCHAR* AssetPathMark = TEXT("/");
	inline constexpr TCHAR AssetPathMarkChar = TEXT('/');

	// The engine names a Blueprint's generated class after the asset with this suffix, and exports no symbol for it.
	inline constexpr const TCHAR* GeneratedClassSuffix = TEXT("_C");

	inline constexpr const TCHAR* SelfOwner = TEXT("self");
	inline constexpr const TCHAR* ParentOwner = TEXT("parent");
	inline constexpr const TCHAR* LocalOwner = TEXT("local");

	/** The words a reference spells before its body, one row per verb except None. */
	struct FVerbWord
	{
		EReferenceVerb Verb;
		const TCHAR* Word;
	};

	TConstArrayView<FVerbWord> VerbWords();

	// Empty for None.
	const TCHAR* VerbWord(EReferenceVerb Verb);

	/** The owner words a reference reads before a type could be named: self, parent and local. */
	TConstArrayView<const TCHAR*> ReservedOwnerWords();

	bool IsReservedOwnerWord(const FString& Word);

	/**
	 * Splits a reference into its verb and body. Only leading whitespace is trimmed: member names may
	 * legally end in spaces, so the body keeps whatever follows the verb verbatim.
	 */
	bool ParseReference(const FString& Text, EReferenceVerb& OutVerb, FString& OutBody, FString& OutError);

	FString MakeReference(EReferenceVerb Verb, const FString& Body);

	/**
	 * Splits "Owner.Member" by the owner's own grammar and never looks inside the member, which may hold
	 * spaces, dots, pipes and backticks. An asset-path owner that could end at either of two dots is
	 * settled by whether it resolves to a class; false if both do or the text has no owner and member.
	 */
	bool SplitMemberReference(const FString& Body, FString& OutOwner, FString& OutMember);

	// Whether Text can be turned into an FName, which asserts on text of NAME_SIZE characters or more. False sets OutError naming the limit.
	bool CheckNameLength(const FString& Text, FString& OutError);

	// A /Package/Asset spelling as an object path; a spelling with an inner '.' is one already.
	FString ObjectPathForAsset(const FString& Spelling);

	// The short name of a native type, or its path when another native type of the same kind shares the name.
	FString TypeSpelling(const UObject& Type);

	// "self" when Context's class chain resolves Owner, else the owner's type spelling.
	FString MemberOwnerSpelling(const UClass& Owner, const UBlueprint* Context);

	// The authored name, which is what a reference spells for a member.
	FString MemberSpelling(const UField& Field);
	FString MemberSpelling(const FField& Field);

	// Native names shared by more than one type of the given kind (UClass, UScriptStruct or UEnum).
	const TSet<FString>& DuplicatedNativeNames(const UClass& Kind);

	// Visits the functions a member reference on Scope can resolve: the class chain, then each interface.
	void ForEachMemberFunction(const UClass* Scope, TFunctionRef<void(UFunction&)> Visit);

	/**
	 * Resolves a type spelling to a UClass, UScriptStruct or UEnum. A /Package/Asset path loads the asset,
	 * with ObjectSuffix appended to the object name ("_C" for a Blueprint class); anything else names a
	 * native type.
	 */
	template <typename T>
	T* ResolveTypeSpelling(const FString& Spelling, const TCHAR* Noun, const TCHAR* ObjectSuffix, FString& OutError);

	UClass* ResolveOwnerSpelling(const FString& Owner, FString& OutError);

	/**
	 * Resolves a function by authored name, then by exact FName. A display-name spelling is recognized
	 * only to name the reference to use in OutError; it never resolves.
	 */
	UFunction* FindMemberFunction(UClass* Scope, const FString& Member, FString& OutError);

	// Resolves a property by authored name, then by exact FName, refusing a name both spell differently. Covers user-defined struct members.
	FProperty* FindMemberProperty(UStruct* Scope, const FString& Member, FString& OutError);

	namespace Private
	{
		/**
		 * A class or struct path spelled as a reference owner: the bare name for native types, the package for assets. A native type whose
		 * name is a reserved owner word keeps its path, so the owner it names is never read as the word.
		 */
		FString OwnerSpellingForPath(const FString& ClassPath, bool bIsClass);

		// The class a read would have named for Class, so both directions normalize alike; Class itself if it has none.
		const UClass* AuthoritativeOrSelf(const UClass* Class);

		// Whether Context's own class chain resolves Owner, which a reference spells as "self".
		bool OwnerIsSelf(const UClass& Owner, const UBlueprint* Context);

		// Drops the census and its module subscription; used when the subscriptions are released.
		void ResetNamingCensus();

		/**
		 * The resolvers behind FindMemberFunction and FindMemberProperty, without a miss message: null means no
		 * member matched, or, with OutAmbiguity set, that more than one did. Creation uses these so a miss can
		 * fall through to the next kind of member.
		 */
		UFunction* FindMemberFunctionExact(UClass* Scope, const FString& Member, FString& OutAmbiguity);
		FProperty* FindMemberPropertyExact(UStruct* Scope, const FString& Member, FString& OutAmbiguity);
	}
}
