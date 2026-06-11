// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/NameTypes.h"

class FProperty;
class FTextProperty;
class FObjectProperty;
class FSoftObjectProperty;
class FStrProperty;
class FVerseStringProperty;

class UClass;
class UObject;
class UScriptStruct;

struct FTopLevelAssetPath;

namespace verse::Private
{

struct FPropertyConversion
{
	static bool IsSamePropertyType(const FProperty* Property);

	static bool CopyCompleteValue_InContainer_VerseToUnreal_String(const UObject* VerseObject, UObject* UE5Object, const FVerseStringProperty* VerseProperty, const FStrProperty* UE5Property);
	static bool CopyCompleteValue_InContainer_VerseToUnreal_Text(const UObject* WorldContext, const UObject* VerseObject, UObject* UE5Object, const FObjectProperty* VerseProperty, const FTextProperty* UE5Property);
	static bool CopyCompleteValue_InContainer_VerseToUnreal_Asset(const UObject* VerseObject, UObject* UE5Object, const FObjectProperty* VerseProperty, const FSoftObjectProperty* UE5Property);
	static bool CopyCompleteValue_InContainer_VerseToUnreal_PropertyInterface(const UObject* VerseObject, UObject* UE5Object, const FObjectProperty* VerseProperty, const FObjectProperty* UE5Property);

	static bool CopyCompleteValue_InContainer_VerseToUnreal(const UObject* WorldContext, const UObject* VerseObject, UObject* UE5Object, FName VersePropertyName);
	static bool CopyCompleteValue_InContainer_VerseToUnreal(const UObject* WorldContext, const UObject* VerseObject, UObject* UE5Object, const FProperty* VerseProperty);
	static bool CopyCompleteValue_InContainer_VerseToUnreal(const UObject* WorldContext, const UObject* VerseObject, UObject* UE5Object, const FProperty* VerseProperty, const FProperty* UE5Property);

	static bool CopyCompleteValue_InContainer_UnrealToVerse(const UObject* WorldContext, const UObject* UE5Object, UObject* VerseObject, FName UE5PropertyName);
	static bool CopyCompleteValue_InContainer_UnrealToVerse(const UObject* WorldContext, const UObject* UE5Object, UObject* VerseObject, const FProperty* UE5Property);
	static bool CopyCompleteValue_InContainer_UnrealToVerse(const UObject* WorldContext, const UObject* UE5Object, UObject* VerseObject, const FProperty* UE5Property, const FProperty* VerseProperty);

private:
	static bool CopyCompleteValue_Direct_VerseToUnreal_String(const UObject* VerseObject, UObject* UE5Object, const FVerseStringProperty* VerseProperty, const FStrProperty* UE5Property, const void* VerseAddress, void* UE5Address);
	static bool CopyCompleteValue_Direct_VerseToUnreal_colorToLinearColor(const UObject* VerseObject, UObject* UE5Object, const FStructProperty* VerseProperty, const FStructProperty* UE5Property, const void* VerseAddress, void* UE5Address);
	static bool CopyCompleteValue_Direct_VerseToUnreal_color_alphaToLinearColor(const UObject* VerseObject, UObject* UE5Object, const FStructProperty* VerseProperty, const FStructProperty* UE5Property, const void* VerseAddress, void* UE5Address);
	static bool CopyCompleteValue_Direct_VerseToUnreal_Struct(const UObject* VerseObject, UObject* UE5Object, const FStructProperty* VerseProperty, const FStructProperty* UE5Property, const void* VerseAddress, void* UE5Address);
	static bool CopyCompleteValue_Direct_VerseToUnreal_Text(const UObject* WorldContext, const UObject* VerseObject, UObject* UE5Object, const FObjectProperty* VerseProperty, const FTextProperty* UE5Property, const void* VerseAddress, void* UE5Address);
	static bool CopyCompleteValue_Direct_VerseToUnreal_Asset(const UObject* VerseObject, UObject* UE5Object, const FObjectProperty* VerseProperty, const FSoftObjectProperty* UE5Property, const void* VerseAddress, void* UE5Address);
	static bool CopyCompleteValue_Direct_VerseToUnreal_PropertyInterface(const UObject* VerseObject, UObject* UE5Object, const FObjectProperty* VerseProperty, const FObjectProperty* UE5Property, const void* VerseAddress, void* UE5Address);
	static bool CopyCompleteValue_Direct_VerseToUnreal(const UObject* WorldContext, const UObject* VerseObject, UObject* UE5Object, const FProperty* VerseProperty, const FProperty* UE5Property, const void* VerseAddress, void* UE5Address);

	static bool CopyCompleteValue_Direct_UnrealToVerse(const UObject* WorldContext, const UObject* UE5Object, UObject* VerseObject, const FProperty* UE5Property, const FProperty* VerseProperty, const void* UE5Address, void* VerseAddress);
	
	static FTopLevelAssetPath GetVerseVector2AssetPath();
	static FTopLevelAssetPath GetVerseVector2iAssetPath();
	static FTopLevelAssetPath GetVerseVector3AssetPath();
	static FTopLevelAssetPath GetVerseRotationAssetPath();
	static FTopLevelAssetPath GetVerseColorAssetPath();
	static FTopLevelAssetPath GetVerseColorAlphaAssetPath();
};

} // namespace
