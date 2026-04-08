// Copyright Epic Games, Inc. All Rights Reserved.

#include "Commands/ECAWidgetTreeCommands.h"
#include "Commands/ECACommand.h"

// Engine - Widget Blueprint
#include "WidgetBlueprint.h"
#include "Blueprint/WidgetTree.h"
#include "Blueprint/UserWidget.h"

// Engine - UMG Components
#include "Components/Widget.h"
#include "Components/PanelWidget.h"
#include "Components/ContentWidget.h"
#include "Components/SizeBox.h"
#include "Components/Overlay.h"
#include "Components/Border.h"
#include "Components/ScaleBox.h"
#include "Components/CanvasPanel.h"
#include "Components/VerticalBox.h"
#include "Components/HorizontalBox.h"
#include "Components/Spacer.h"
#include "Components/StackBox.h"
#include "Components/StackBoxSlot.h"
#include "Components/TextBlock.h"
#include "Components/Image.h"

// Engine - Widget Animation
#include "Animation/WidgetAnimation.h"
#include "MovieScene.h"


// Engine - UMG Slots
#include "Components/PanelSlot.h"
#include "Components/SlateWrapperTypes.h"
#include "Components/OverlaySlot.h"
#include "Components/VerticalBoxSlot.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/SizeBoxSlot.h"
#include "Components/CanvasPanelSlot.h"

// Engine - Blueprint utilities
#include "Editor.h"
#include "FileHelpers.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "K2Node_FunctionEntry.h"
#include "EdGraphSchema_K2.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "MVVMBlueprintView.h"
#include "MVVMBlueprintViewBinding.h"
#include "MVVMBlueprintViewModelContext.h"
#include "MVVMEditorSubsystem.h"
#include "MVVMPropertyPath.h"
#include "UObject/UObjectIterator.h"
#include "UObject/SavePackage.h"

// Engine - Materials (for set_image_brush)
#include "Materials/MaterialInterface.h"
#include "Engine/Texture2D.h"

// Engine - PostBufferUpdate (for set_post_buffer_update_config)
#include "Components/PostBufferUpdate.h"
#include "Components/PostBufferBlurUpdater.h"
#include "Rendering/SlateRendererTypes.h"

// Engine - Reflection (for set_widget_property generic fallback)
#include "JsonObjectConverter.h"
#include "UObject/FieldIterator.h"
#include "UObject/UnrealType.h"

/**
 * Try to set a property on a UObject from a JSON value using UE reflection.
 * Handles: bool, int32, float, double, FString, FName, FText, byte/enum (by name or value),
 * FVector2D, FLinearColor, FVector, and complex structs via FJsonObjectConverter.
 * @return true if the property was found and set successfully.
 */
static bool TrySetPropertyFromJson(UObject* Object, const FString& PropName, const TSharedPtr<FJsonValue>& PropValue)
{
	if (!Object || !PropValue.IsValid()) { return false; }

	FProperty* Property = Object->GetClass()->FindPropertyByName(FName(*PropName));
	if (!Property)
	{
		for (TFieldIterator<FProperty> It(Object->GetClass()); It; ++It)
		{
			if (It->GetName().Equals(PropName, ESearchCase::IgnoreCase))
			{
				Property = *It;
				break;
			}
		}
	}
	if (!Property) { return false; }

	void* ValuePtr = Property->ContainerPtrToValuePtr<void>(Object);

	if (FBoolProperty* BoolProp = CastField<FBoolProperty>(Property))
	{
		bool bValue = false;
		if (PropValue->TryGetBool(bValue)) { BoolProp->SetPropertyValue(ValuePtr, bValue); return true; }
	}
	else if (FIntProperty* IntProp = CastField<FIntProperty>(Property))
	{
		double NumVal = 0;
		if (PropValue->TryGetNumber(NumVal)) { IntProp->SetPropertyValue(ValuePtr, (int32)NumVal); return true; }
	}
	else if (FFloatProperty* FloatProp = CastField<FFloatProperty>(Property))
	{
		double NumVal = 0;
		if (PropValue->TryGetNumber(NumVal)) { FloatProp->SetPropertyValue(ValuePtr, (float)NumVal); return true; }
	}
	else if (FDoubleProperty* DoubleProp = CastField<FDoubleProperty>(Property))
	{
		double NumVal = 0;
		if (PropValue->TryGetNumber(NumVal)) { DoubleProp->SetPropertyValue(ValuePtr, NumVal); return true; }
	}
	else if (FStrProperty* StrProp = CastField<FStrProperty>(Property))
	{
		FString StrVal;
		if (PropValue->TryGetString(StrVal)) { StrProp->SetPropertyValue(ValuePtr, StrVal); return true; }
	}
	else if (FNameProperty* NameProp = CastField<FNameProperty>(Property))
	{
		FString StrVal;
		if (PropValue->TryGetString(StrVal)) { NameProp->SetPropertyValue(ValuePtr, FName(*StrVal)); return true; }
	}
	else if (FTextProperty* TextProp = CastField<FTextProperty>(Property))
	{
		FString StrVal;
		if (PropValue->TryGetString(StrVal)) { TextProp->SetPropertyValue(ValuePtr, FText::FromString(StrVal)); return true; }
	}
	else if (FByteProperty* ByteProp = CastField<FByteProperty>(Property))
	{
		if (ByteProp->Enum)
		{
			FString StrVal;
			if (PropValue->TryGetString(StrVal))
			{
				int64 EnumValue = ByteProp->Enum->GetValueByNameString(StrVal);
				if (EnumValue != INDEX_NONE) { ByteProp->SetPropertyValue(ValuePtr, (uint8)EnumValue); return true; }
			}
		}
		double NumVal = 0;
		if (PropValue->TryGetNumber(NumVal)) { ByteProp->SetPropertyValue(ValuePtr, (uint8)NumVal); return true; }
	}
	else if (FEnumProperty* EnumProp = CastField<FEnumProperty>(Property))
	{
		FString StrVal;
		if (PropValue->TryGetString(StrVal))
		{
			int64 EnumValue = EnumProp->GetEnum()->GetValueByNameString(StrVal);
			if (EnumValue != INDEX_NONE)
			{
				EnumProp->GetUnderlyingProperty()->SetIntPropertyValue(ValuePtr, EnumValue);
				return true;
			}
		}
		double NumVal = 0;
		if (PropValue->TryGetNumber(NumVal))
		{
			EnumProp->GetUnderlyingProperty()->SetIntPropertyValue(ValuePtr, (int64)NumVal);
			return true;
		}
	}
	else if (FStructProperty* StructProp = CastField<FStructProperty>(Property))
	{
		const TSharedPtr<FJsonObject>* ObjVal = nullptr;
		if (PropValue->TryGetObject(ObjVal) && ObjVal && ObjVal->IsValid())
		{
			if (StructProp->Struct == TBaseStructure<FVector2D>::Get())
			{
				FVector2D& Vec = *static_cast<FVector2D*>(ValuePtr);
				(*ObjVal)->TryGetNumberField(TEXT("X"), Vec.X); (*ObjVal)->TryGetNumberField(TEXT("x"), Vec.X);
				(*ObjVal)->TryGetNumberField(TEXT("Y"), Vec.Y); (*ObjVal)->TryGetNumberField(TEXT("y"), Vec.Y);
				return true;
			}
			else if (StructProp->Struct == TBaseStructure<FLinearColor>::Get())
			{
				FLinearColor& Color = *static_cast<FLinearColor*>(ValuePtr);
				double R = Color.R, G = Color.G, B = Color.B, A = Color.A;
				(*ObjVal)->TryGetNumberField(TEXT("r"), R); (*ObjVal)->TryGetNumberField(TEXT("R"), R);
				(*ObjVal)->TryGetNumberField(TEXT("g"), G); (*ObjVal)->TryGetNumberField(TEXT("G"), G);
				(*ObjVal)->TryGetNumberField(TEXT("b"), B); (*ObjVal)->TryGetNumberField(TEXT("B"), B);
				(*ObjVal)->TryGetNumberField(TEXT("a"), A); (*ObjVal)->TryGetNumberField(TEXT("A"), A);
				Color = FLinearColor(R, G, B, A);
				return true;
			}
			else if (StructProp->Struct == TBaseStructure<FVector>::Get())
			{
				FVector& Vec = *static_cast<FVector*>(ValuePtr);
				(*ObjVal)->TryGetNumberField(TEXT("X"), Vec.X); (*ObjVal)->TryGetNumberField(TEXT("x"), Vec.X);
				(*ObjVal)->TryGetNumberField(TEXT("Y"), Vec.Y); (*ObjVal)->TryGetNumberField(TEXT("y"), Vec.Y);
				(*ObjVal)->TryGetNumberField(TEXT("Z"), Vec.Z); (*ObjVal)->TryGetNumberField(TEXT("z"), Vec.Z);
				return true;
			}
			else if (FJsonObjectConverter::JsonObjectToUStruct(ObjVal->ToSharedRef(), StructProp->Struct, ValuePtr))
			{
				return true;
			}
		}
	}

	return false;
}

// Forward declaration — defined later in this file, but needed by TrySetWidgetPropertyFromJson
static ESlateVisibility ParseVisibility(const FString& Value);

/**
 * Try to set a widget property using typed setter fast paths first, then reflection fallback.
 * Uses UWidget API methods (SetVisibility, SetWidthOverride, SetSize, etc.) where they exist
 * to correctly enable override flags and trigger rebuilds. Falls back to TrySetPropertyFromJson
 * for properties without dedicated setters.
 * @return true if the property was set successfully.
 */
static bool TrySetWidgetPropertyFromJson(UWidget* Widget, const FString& PropName, const TSharedPtr<FJsonValue>& PropValue)
{
	if (!Widget || !PropValue.IsValid()) { return false; }

	// --- Universal UWidget properties (use API methods for correct side effects) ---
	// When a fast path matches by name, it is authoritative — return false on type
	// mismatch rather than falling through to reflection, which would bypass the
	// API method's side effects (layout invalidation, rebuild, etc.).
	if (PropName.Equals(TEXT("Visibility"), ESearchCase::IgnoreCase))
	{
		FString VisStr;
		if (PropValue->TryGetString(VisStr)) { Widget->SetVisibility(ParseVisibility(VisStr)); return true; }
		return false;
	}
	else if (PropName.Equals(TEXT("RenderOpacity"), ESearchCase::IgnoreCase))
	{
		double Val = 1.0;
		if (PropValue->TryGetNumber(Val)) { Widget->SetRenderOpacity(Val); return true; }
		return false;
	}
	else if (PropName.Equals(TEXT("IsEnabled"), ESearchCase::IgnoreCase))
	{
		bool bVal = true;
		if (PropValue->TryGetBool(bVal)) { Widget->SetIsEnabled(bVal); return true; }
		return false;
	}
	else if (PropName.Equals(TEXT("ToolTipText"), ESearchCase::IgnoreCase))
	{
		FString Str;
		if (PropValue->TryGetString(Str)) { Widget->SetToolTipText(FText::FromString(Str)); return true; }
		return false;
	}
	else if (PropName.Equals(TEXT("bIsVariable"), ESearchCase::IgnoreCase))
	{
		bool bVal = false;
		if (PropValue->TryGetBool(bVal)) { Widget->bIsVariable = bVal; return true; }
		return false;
	}

	// --- USizeBox overrides (SetXxxOverride enables bOverride_Xxx + triggers rebuild) ---
	// Name-matched fast paths return false on type mismatch to prevent reflection bypass.
	if (USizeBox* SizeBox = Cast<USizeBox>(Widget))
	{
		if (PropName.Equals(TEXT("WidthOverride"), ESearchCase::IgnoreCase))
		{
			double Val = 0; if (PropValue->TryGetNumber(Val)) { SizeBox->SetWidthOverride(Val); return true; }
			return false;
		}
		else if (PropName.Equals(TEXT("HeightOverride"), ESearchCase::IgnoreCase))
		{
			double Val = 0; if (PropValue->TryGetNumber(Val)) { SizeBox->SetHeightOverride(Val); return true; }
			return false;
		}
		else if (PropName.Equals(TEXT("MinDesiredWidth"), ESearchCase::IgnoreCase))
		{
			double Val = 0; if (PropValue->TryGetNumber(Val)) { SizeBox->SetMinDesiredWidth(Val); return true; }
			return false;
		}
		else if (PropName.Equals(TEXT("MinDesiredHeight"), ESearchCase::IgnoreCase))
		{
			double Val = 0; if (PropValue->TryGetNumber(Val)) { SizeBox->SetMinDesiredHeight(Val); return true; }
			return false;
		}
		else if (PropName.Equals(TEXT("MaxDesiredWidth"), ESearchCase::IgnoreCase))
		{
			double Val = 0; if (PropValue->TryGetNumber(Val)) { SizeBox->SetMaxDesiredWidth(Val); return true; }
			return false;
		}
		else if (PropName.Equals(TEXT("MaxDesiredHeight"), ESearchCase::IgnoreCase))
		{
			double Val = 0; if (PropValue->TryGetNumber(Val)) { SizeBox->SetMaxDesiredHeight(Val); return true; }
			return false;
		}
	}

	// --- UTextBlock ---
	if (UTextBlock* TextBlock = Cast<UTextBlock>(Widget))
	{
		if (PropName.Equals(TEXT("Text"), ESearchCase::IgnoreCase))
		{
			FString Str;
			if (PropValue->TryGetString(Str)) { TextBlock->SetText(FText::FromString(Str)); return true; }
			return false;
		}
		else if (PropName.Equals(TEXT("ColorAndOpacity"), ESearchCase::IgnoreCase))
		{
			const TSharedPtr<FJsonObject>* ColorObj = nullptr;
			if (PropValue->TryGetObject(ColorObj) && ColorObj)
			{
				double R=1,G=1,B=1,A=1;
				(*ColorObj)->TryGetNumberField(TEXT("r"),R); (*ColorObj)->TryGetNumberField(TEXT("g"),G);
				(*ColorObj)->TryGetNumberField(TEXT("b"),B); (*ColorObj)->TryGetNumberField(TEXT("a"),A);
				TextBlock->SetColorAndOpacity(FSlateColor(FLinearColor(R,G,B,A)));
				return true;
			}
			return false;
		}
	}

	// --- USpacer size (SetSize triggers rebuild) ---
	if (USpacer* Spacer = Cast<USpacer>(Widget))
	{
		if (PropName.Equals(TEXT("Size"), ESearchCase::IgnoreCase) || PropName.Equals(TEXT("DesiredSize"), ESearchCase::IgnoreCase))
		{
			const TSharedPtr<FJsonObject>* SizeObj = nullptr;
			if (PropValue->TryGetObject(SizeObj) && SizeObj && SizeObj->IsValid())
			{
				const FVector2D CurrentSize = Spacer->GetSize();
				double X = CurrentSize.X, Y = CurrentSize.Y;
				(*SizeObj)->TryGetNumberField(TEXT("X"), X); (*SizeObj)->TryGetNumberField(TEXT("x"), X);
				(*SizeObj)->TryGetNumberField(TEXT("Y"), Y); (*SizeObj)->TryGetNumberField(TEXT("y"), Y);
				Spacer->SetSize(FVector2D(X, Y));
				return true;
			}
			double Val = 0;
			if (PropValue->TryGetNumber(Val)) { Spacer->SetSize(FVector2D(Spacer->GetSize().X, Val)); return true; }
			return false;
		}
	}

	// --- UImage ---
	if (UImage* Image = Cast<UImage>(Widget))
	{
		if (PropName.Equals(TEXT("ColorAndOpacity"), ESearchCase::IgnoreCase))
		{
			const TSharedPtr<FJsonObject>* ColorObj = nullptr;
			if (PropValue->TryGetObject(ColorObj) && ColorObj)
			{
				double R=1,G=1,B=1,A=1;
				(*ColorObj)->TryGetNumberField(TEXT("r"),R); (*ColorObj)->TryGetNumberField(TEXT("g"),G);
				(*ColorObj)->TryGetNumberField(TEXT("b"),B); (*ColorObj)->TryGetNumberField(TEXT("a"),A);
				Image->SetColorAndOpacity(FLinearColor(R,G,B,A));
				return true;
			}
			return false;
		}
		else if (PropName.Equals(TEXT("Opacity"), ESearchCase::IgnoreCase))
		{
			double Val = 1.0;
			if (PropValue->TryGetNumber(Val)) { Image->SetOpacity(Val); return true; }
			return false;
		}
	}

	// --- Reflection fallback for any other UPROPERTY ---
	return TrySetPropertyFromJson(Widget, PropName, PropValue);
}

// Register all widget tree commands
REGISTER_ECA_COMMAND(FECACommand_WrapWidget)
REGISTER_ECA_COMMAND(FECACommand_UnwrapWidget)
REGISTER_ECA_COMMAND(FECACommand_ReparentWidget)
REGISTER_ECA_COMMAND(FECACommand_SetSlotProperty)
REGISTER_ECA_COMMAND(FECACommand_SetWidgetProperty)
REGISTER_ECA_COMMAND(FECACommand_AddChildWidget)
REGISTER_ECA_COMMAND(FECACommand_CompileWidgetBlueprint)
REGISTER_ECA_COMMAND(FECACommand_RemoveWidget)
REGISTER_ECA_COMMAND(FECACommand_SetImageBrush)
REGISTER_ECA_COMMAND(FECACommand_SetPostBufferUpdateConfig)
REGISTER_ECA_COMMAND(FECACommand_RenameWidget)
REGISTER_ECA_COMMAND(FECACommand_GetSlotProperty)
REGISTER_ECA_COMMAND(FECACommand_CreateWidgetAnimation)

REGISTER_ECA_COMMAND(FECACommand_SetWidgetDesignSize)


//------------------------------------------------------------------------------
// Shared Helper Functions
//------------------------------------------------------------------------------

static UWidgetBlueprint* LoadWidgetBlueprintFromPath(const FString& WidgetPath)
{
	// Try loading directly
	UWidgetBlueprint* WBP = LoadObject<UWidgetBlueprint>(nullptr, *WidgetPath);
	if (WBP)
	{
		return WBP;
	}

	// Try with common prefix patterns for short paths
	if (!WidgetPath.StartsWith(TEXT("/")))
	{
		WBP = LoadObject<UWidgetBlueprint>(nullptr, *FString::Printf(TEXT("/Game/%s"), *WidgetPath));
		if (WBP)
		{
			return WBP;
		}
	}

	return nullptr;
}

static EHorizontalAlignment ParseHorizontalAlignment(const FString& Value)
{
	if (Value.Equals(TEXT("Left"), ESearchCase::IgnoreCase)) return HAlign_Left;
	if (Value.Equals(TEXT("Center"), ESearchCase::IgnoreCase)) return HAlign_Center;
	if (Value.Equals(TEXT("Right"), ESearchCase::IgnoreCase)) return HAlign_Right;
	if (Value.Equals(TEXT("Fill"), ESearchCase::IgnoreCase)) return HAlign_Fill;
	return HAlign_Fill; // Default
}

static EVerticalAlignment ParseVerticalAlignment(const FString& Value)
{
	if (Value.Equals(TEXT("Top"), ESearchCase::IgnoreCase)) return VAlign_Top;
	if (Value.Equals(TEXT("Center"), ESearchCase::IgnoreCase)) return VAlign_Center;
	if (Value.Equals(TEXT("Bottom"), ESearchCase::IgnoreCase)) return VAlign_Bottom;
	if (Value.Equals(TEXT("Fill"), ESearchCase::IgnoreCase)) return VAlign_Fill;
	return VAlign_Fill; // Default
}

static ESlateVisibility ParseVisibility(const FString& Value)
{
	if (Value.Equals(TEXT("Visible"), ESearchCase::IgnoreCase)) return ESlateVisibility::Visible;
	if (Value.Equals(TEXT("Collapsed"), ESearchCase::IgnoreCase)) return ESlateVisibility::Collapsed;
	if (Value.Equals(TEXT("Hidden"), ESearchCase::IgnoreCase)) return ESlateVisibility::Hidden;
	if (Value.Equals(TEXT("HitTestInvisible"), ESearchCase::IgnoreCase)) return ESlateVisibility::HitTestInvisible;
	if (Value.Equals(TEXT("SelfHitTestInvisible"), ESearchCase::IgnoreCase)) return ESlateVisibility::SelfHitTestInvisible;
	return ESlateVisibility::Visible; // Default
}

static FMargin ParsePadding(const TSharedPtr<FJsonObject>& PaddingObj)
{
	FMargin Padding(0);
	if (PaddingObj.IsValid())
	{
		double Left = 0, Top = 0, Right = 0, Bottom = 0;
		PaddingObj->TryGetNumberField(TEXT("left"), Left);
		PaddingObj->TryGetNumberField(TEXT("top"), Top);
		PaddingObj->TryGetNumberField(TEXT("right"), Right);
		PaddingObj->TryGetNumberField(TEXT("bottom"), Bottom);
		Padding = FMargin(Left, Top, Right, Bottom);
	}
	return Padding;
}

/**
 * Ensure all widgets in the tree have GUIDs registered with the WidgetBlueprint.
 * The compiler's ValidateAndFixUpVariableGuids will ensure-fail on any widget
 * that was added to the tree without a corresponding GUID entry.
 * Call this before MarkBlueprintAsStructurallyModified.
 */
static void EnsureAllWidgetGuids(UWidgetBlueprint* WidgetBlueprint)
{
	if (!WidgetBlueprint || !WidgetBlueprint->WidgetTree)
	{
		return;
	}

	WidgetBlueprint->WidgetTree->ForEachWidget([WidgetBlueprint](UWidget* Widget)
	{
		if (Widget && !WidgetBlueprint->WidgetVariableNameToGuidMap.Contains(Widget->GetFName()))
		{
			WidgetBlueprint->OnVariableAdded(Widget->GetFName());
		}
	});
}

/**
 * Find a UClass for any UWidget subclass by name.
 * Searches engine UMG classes, then project classes via UClass iterator.
 */
static UClass* FindWidgetClass(const FString& ClassName)
{
	// Try common engine classes first (fast path)
	static const TMap<FString, UClass*> EngineWidgets = []() {
		TMap<FString, UClass*> Map;
		Map.Add(TEXT("TextBlock"), UTextBlock::StaticClass());
		Map.Add(TEXT("Image"), UImage::StaticClass());
		Map.Add(TEXT("SizeBox"), USizeBox::StaticClass());
		Map.Add(TEXT("Overlay"), UOverlay::StaticClass());
		Map.Add(TEXT("Border"), UBorder::StaticClass());
		Map.Add(TEXT("ScaleBox"), UScaleBox::StaticClass());
		Map.Add(TEXT("CanvasPanel"), UCanvasPanel::StaticClass());
		Map.Add(TEXT("VerticalBox"), UVerticalBox::StaticClass());
		Map.Add(TEXT("HorizontalBox"), UHorizontalBox::StaticClass());
		Map.Add(TEXT("StackBox"), UStackBox::StaticClass());
		return Map;
	}();

	// Case-insensitive engine class lookup
	for (const auto& Pair : EngineWidgets)
	{
		if (Pair.Key.Equals(ClassName, ESearchCase::IgnoreCase))
		{
			return Pair.Value;
		}
	}

	// Strip 'U' prefix if present for engine lookup
	FString SearchName = ClassName;
	if (SearchName.StartsWith(TEXT("U")))
	{
		SearchName = SearchName.RightChop(1);
		for (const auto& Pair : EngineWidgets)
		{
			if (Pair.Key.Equals(SearchName, ESearchCase::IgnoreCase))
			{
				return Pair.Value;
			}
		}
	}

	// Search all loaded UWidget subclasses (covers project/plugin types like CommonTextBlock, WBP_*_C)
	// Try both the exact name and with _C suffix (Blueprint Generated Class convention)
	FString NameWithC = ClassName.EndsWith(TEXT("_C")) ? ClassName : ClassName + TEXT("_C");
	for (TObjectIterator<UClass> It; It; ++It)
	{
		UClass* Class = *It;
		if (Class->IsChildOf(UWidget::StaticClass()) && !Class->HasAnyClassFlags(CLASS_Abstract))
		{
			const FString& Name = Class->GetName();
			if (Name.Equals(ClassName, ESearchCase::IgnoreCase) || Name.Equals(NameWithC, ESearchCase::IgnoreCase))
			{
				return Class;
			}
		}
	}

	// Asset Registry fallback: find unloaded Blueprint assets by name and load them.
	// This handles GameFeature plugin widgets that aren't in memory yet.
	{
		FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
		IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();

		// Search for a Blueprint asset matching the class name (without _C suffix)
		FString BaseName = ClassName;
		if (BaseName.EndsWith(TEXT("_C")))
		{
			BaseName = BaseName.LeftChop(2);
		}

		TArray<FAssetData> FoundAssets;
		AssetRegistry.GetAssetsByClass(UBlueprint::StaticClass()->GetClassPathName(), FoundAssets);

		for (const FAssetData& Asset : FoundAssets)
		{
			if (Asset.AssetName.ToString().Equals(BaseName, ESearchCase::IgnoreCase))
			{
				// Load the Blueprint and get its generated class
				UBlueprint* BP = Cast<UBlueprint>(Asset.GetAsset());
				if (BP && BP->GeneratedClass && BP->GeneratedClass->IsChildOf(UWidget::StaticClass()))
				{
					return BP->GeneratedClass;
				}
			}
		}

		// Also search WidgetBlueprint — GetAssetsByClass uses exact class match,
		// so the UBlueprint pass above does NOT return UWidgetBlueprint assets.
		FoundAssets.Reset();
		AssetRegistry.GetAssetsByClass(UWidgetBlueprint::StaticClass()->GetClassPathName(), FoundAssets);

		for (const FAssetData& Asset : FoundAssets)
		{
			if (Asset.AssetName.ToString().Equals(BaseName, ESearchCase::IgnoreCase))
			{
				UBlueprint* BP = Cast<UBlueprint>(Asset.GetAsset());
				if (BP && BP->GeneratedClass && BP->GeneratedClass->IsChildOf(UWidget::StaticClass()))
				{
					return BP->GeneratedClass;
				}
			}
		}
	}

	return nullptr;
}

/**
 * Find a UClass for a panel widget by name.
 * Searches common UMG panel/content widget classes.
 */
static UClass* FindPanelWidgetClass(const FString& ClassName)
{
	// Direct lookup table for common wrapper classes
	static const TMap<FString, UClass*> ClassMap = []() {
		TMap<FString, UClass*> Map;
		Map.Add(TEXT("SizeBox"), USizeBox::StaticClass());
		Map.Add(TEXT("Overlay"), UOverlay::StaticClass());
		Map.Add(TEXT("Border"), UBorder::StaticClass());
		Map.Add(TEXT("ScaleBox"), UScaleBox::StaticClass());
		Map.Add(TEXT("CanvasPanel"), UCanvasPanel::StaticClass());
		Map.Add(TEXT("VerticalBox"), UVerticalBox::StaticClass());
		Map.Add(TEXT("HorizontalBox"), UHorizontalBox::StaticClass());
		Map.Add(TEXT("StackBox"), UStackBox::StaticClass());
		return Map;
	}();

	// Case-insensitive search
	for (const auto& Pair : ClassMap)
	{
		if (Pair.Key.Equals(ClassName, ESearchCase::IgnoreCase))
		{
			return Pair.Value;
		}
	}

	// Try with 'U' prefix stripped/added
	FString SearchName = ClassName;
	if (SearchName.StartsWith(TEXT("U")))
	{
		SearchName = SearchName.RightChop(1);
	}
	for (const auto& Pair : ClassMap)
	{
		if (Pair.Key.Equals(SearchName, ESearchCase::IgnoreCase))
		{
			return Pair.Value;
		}
	}

	// Fallback: try FindObject for any UPanelWidget subclass
	UClass* FoundClass = FindObject<UClass>(nullptr, *FString::Printf(TEXT("/Script/UMG.%s"), *ClassName));
	if (FoundClass && FoundClass->IsChildOf(UPanelWidget::StaticClass()))
	{
		return FoundClass;
	}

	return nullptr;
}

//------------------------------------------------------------------------------
// WrapWidget
//------------------------------------------------------------------------------

FECACommandResult FECACommand_WrapWidget::Execute(const TSharedPtr<FJsonObject>& Params)
{
	// Parse required parameters
	FString WidgetPath;
	if (!GetStringParam(Params, TEXT("widget_path"), WidgetPath))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: widget_path"));
	}

	FString WidgetName;
	if (!GetStringParam(Params, TEXT("widget_name"), WidgetName))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: widget_name"));
	}

	FString WrapperClassName;
	if (!GetStringParam(Params, TEXT("wrapper_class"), WrapperClassName))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: wrapper_class"));
	}

	FString WrapperName;
	GetStringParam(Params, TEXT("wrapper_name"), WrapperName, false);

	// Load the Widget Blueprint
	UWidgetBlueprint* WidgetBlueprint = LoadWidgetBlueprintFromPath(WidgetPath);
	if (!WidgetBlueprint)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Widget Blueprint not found: %s"), *WidgetPath));
	}

	UWidgetTree* WidgetTree = WidgetBlueprint->WidgetTree;
	if (!WidgetTree)
	{
		return FECACommandResult::Error(TEXT("Widget Blueprint has no widget tree"));
	}

	// Find the target widget
	UWidget* TargetWidget = WidgetTree->FindWidget(FName(*WidgetName));
	if (!TargetWidget)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Widget not found: %s"), *WidgetName));
	}

	// Find the wrapper class
	UClass* WrapperClass = FindPanelWidgetClass(WrapperClassName);
	if (!WrapperClass)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Widget class not found: %s. Valid classes: SizeBox, Overlay, Border, ScaleBox, CanvasPanel, VerticalBox, HorizontalBox, StackBox"), *WrapperClassName));
	}

	// Auto-generate wrapper name if not provided
	if (WrapperName.IsEmpty())
	{
		WrapperName = FString::Printf(TEXT("%s_%s"), *WrapperClass->GetName(), *WidgetName);
	}

	// Check for name collision
	if (WidgetTree->FindWidget(FName(*WrapperName)))
	{
		return FECACommandResult::Error(FString::Printf(TEXT("A widget named '%s' already exists in the tree. Provide a unique wrapper_name."), *WrapperName));
	}

	// Find the target's parent and index
	int32 ChildIndex = INDEX_NONE;
	UPanelWidget* ParentWidget = WidgetTree->FindWidgetParent(TargetWidget, ChildIndex);

	// Construct the wrapper widget
	UPanelWidget* WrapperWidget = WidgetTree->ConstructWidget<UPanelWidget>(WrapperClass, FName(*WrapperName));
	if (!WrapperWidget)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Failed to construct wrapper widget of class: %s"), *WrapperClassName));
	}

	WrapperWidget->SetFlags(RF_Transactional);

	// Perform the wrap operation
	FString ParentName;
	if (ParentWidget)
	{
		// Case 1: Widget has a parent - replace the widget at its index with the wrapper,
		// then add the widget as a child of the wrapper
		ParentName = ParentWidget->GetName();
		ParentWidget->ReplaceChildAt(ChildIndex, WrapperWidget);
		WrapperWidget->AddChild(TargetWidget);
	}
	else if (TargetWidget == WidgetTree->RootWidget)
	{
		// Case 2: Widget is the root - make the wrapper the new root
		ParentName = TEXT("[root]");
		WidgetTree->RootWidget = WrapperWidget;
		WrapperWidget->AddChild(TargetWidget);
	}
	else
	{
		// Clean up the orphaned wrapper before returning
		WidgetTree->RemoveWidget(WrapperWidget);
		return FECACommandResult::Error(TEXT("Widget has no parent and is not the root widget. Cannot determine where to insert wrapper."));
	}

	// Ensure all widgets have GUIDs, then mark blueprint as modified (dirty + recompile)
	EnsureAllWidgetGuids(WidgetBlueprint);
	FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(WidgetBlueprint);

	// Build result
	TSharedPtr<FJsonObject> Result = MakeResult();
	Result->SetStringField(TEXT("wrapper_name"), WrapperName);
	Result->SetStringField(TEXT("wrapper_class"), WrapperClass->GetName());
	Result->SetStringField(TEXT("wrapped_widget"), WidgetName);
	Result->SetStringField(TEXT("parent"), ParentName);
	return FECACommandResult::Success(Result);
}

//------------------------------------------------------------------------------
// UnwrapWidget
//------------------------------------------------------------------------------

FECACommandResult FECACommand_UnwrapWidget::Execute(const TSharedPtr<FJsonObject>& Params)
{
	// Parse required parameters
	FString WidgetPath;
	if (!GetStringParam(Params, TEXT("widget_path"), WidgetPath))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: widget_path"));
	}

	FString WidgetName;
	if (!GetStringParam(Params, TEXT("widget_name"), WidgetName))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: widget_name"));
	}

	// Load the Widget Blueprint
	UWidgetBlueprint* WidgetBlueprint = LoadWidgetBlueprintFromPath(WidgetPath);
	if (!WidgetBlueprint)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Widget Blueprint not found: %s"), *WidgetPath));
	}

	UWidgetTree* WidgetTree = WidgetBlueprint->WidgetTree;
	if (!WidgetTree)
	{
		return FECACommandResult::Error(TEXT("Widget Blueprint has no widget tree"));
	}

	// Find the wrapper widget
	UWidget* WrapperAsWidget = WidgetTree->FindWidget(FName(*WidgetName));
	if (!WrapperAsWidget)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Widget not found: %s"), *WidgetName));
	}

	UPanelWidget* WrapperWidget = Cast<UPanelWidget>(WrapperAsWidget);
	if (!WrapperWidget)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Widget '%s' is not a panel widget and cannot be unwrapped"), *WidgetName));
	}

	// Handle based on child count
	int32 ChildCount = WrapperWidget->GetChildrenCount();
	if (ChildCount > 1)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Widget '%s' has %d children. Can only unwrap widgets with 0 or 1 children."), *WidgetName, ChildCount));
	}

	// Find the wrapper's parent
	int32 WrapperIndex = INDEX_NONE;
	UPanelWidget* ParentWidget = WidgetTree->FindWidgetParent(WrapperAsWidget, WrapperIndex);

	FString ParentName;
	FString ChildName = TEXT("[none]");

	if (ChildCount == 1)
	{
		// Has one child — promote it to take the wrapper's place
		UWidget* ChildWidget = WrapperWidget->GetChildAt(0);
		if (!ChildWidget)
		{
			return FECACommandResult::Error(TEXT("Child widget is null"));
		}

		ChildName = ChildWidget->GetName();
		ChildWidget->RemoveFromParent();

		if (ParentWidget)
		{
			ParentName = ParentWidget->GetName();
			ParentWidget->ReplaceChildAt(WrapperIndex, ChildWidget);
		}
		else if (WrapperAsWidget == WidgetTree->RootWidget)
		{
			ParentName = TEXT("[root]");
			WidgetTree->RootWidget = ChildWidget;
		}
		else
		{
			WrapperWidget->AddChild(ChildWidget);
			return FECACommandResult::Error(TEXT("Wrapper has no parent and is not the root widget. Cannot determine where to place the promoted child."));
		}
	}
	else
	{
		// Empty panel (0 children) — just remove it
		if (ParentWidget)
		{
			ParentName = ParentWidget->GetName();
			ParentWidget->RemoveChild(WrapperAsWidget);
		}
		else if (WrapperAsWidget == WidgetTree->RootWidget)
		{
			return FECACommandResult::Error(TEXT("Cannot remove the root widget when it has no children. Add a child first, or use wrap_widget to replace the root."));
		}
		else
		{
			return FECACommandResult::Error(TEXT("Wrapper has no parent and is not the root widget."));
		}
	}

	// Remove the wrapper from the tree
	WidgetTree->RemoveWidget(WrapperAsWidget);

	// Ensure all widgets have GUIDs, then mark blueprint as modified
	EnsureAllWidgetGuids(WidgetBlueprint);
	FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(WidgetBlueprint);

	// Build result
	TSharedPtr<FJsonObject> Result = MakeResult();
	Result->SetStringField(TEXT("removed_wrapper"), WidgetName);
	Result->SetStringField(TEXT("promoted_child"), ChildName);
	Result->SetStringField(TEXT("new_parent"), ParentName);
	return FECACommandResult::Success(Result);
}

//------------------------------------------------------------------------------
// ReparentWidget
//------------------------------------------------------------------------------

FECACommandResult FECACommand_ReparentWidget::Execute(const TSharedPtr<FJsonObject>& Params)
{
	// Parse required parameters
	FString WidgetPath;
	if (!GetStringParam(Params, TEXT("widget_path"), WidgetPath))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: widget_path"));
	}

	FString WidgetName;
	if (!GetStringParam(Params, TEXT("widget_name"), WidgetName))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: widget_name"));
	}

	FString NewParentName;
	if (!GetStringParam(Params, TEXT("new_parent_name"), NewParentName))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: new_parent_name"));
	}

	int32 InsertIndex = -1;
	GetIntParam(Params, TEXT("insert_index"), InsertIndex, false);

	// Load the Widget Blueprint
	UWidgetBlueprint* WidgetBlueprint = LoadWidgetBlueprintFromPath(WidgetPath);
	if (!WidgetBlueprint)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Widget Blueprint not found: %s"), *WidgetPath));
	}

	UWidgetTree* WidgetTree = WidgetBlueprint->WidgetTree;
	if (!WidgetTree)
	{
		return FECACommandResult::Error(TEXT("Widget Blueprint has no widget tree"));
	}

	// Find both widgets
	UWidget* Widget = WidgetTree->FindWidget(FName(*WidgetName));
	if (!Widget)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Widget not found: %s"), *WidgetName));
	}

	UWidget* NewParentAsWidget = WidgetTree->FindWidget(FName(*NewParentName));
	if (!NewParentAsWidget)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Target parent widget not found: %s"), *NewParentName));
	}

	UPanelWidget* NewParent = Cast<UPanelWidget>(NewParentAsWidget);
	if (!NewParent)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Target '%s' is not a panel widget and cannot accept children"), *NewParentName));
	}

	// Self-reparent guard
	if (Widget == NewParentAsWidget)
	{
		return FECACommandResult::Error(TEXT("Cannot reparent a widget to itself."));
	}

	// Root widget guard - reparenting root corrupts the tree
	if (Widget == WidgetTree->RootWidget)
	{
		return FECACommandResult::Error(TEXT("Cannot reparent the root widget. Use wrap_widget to insert a new root, or restructure the hierarchy."));
	}

	// Check if the new parent can accept more children
	if (!NewParent->CanAddMoreChildren())
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Target '%s' cannot accept more children (it is a %s which already has a child)"), *NewParentName, *NewParent->GetClass()->GetName()));
	}

	// Circular reparent check: ensure new parent is not a descendant of the widget
	if (UPanelWidget* WidgetAsPanel = Cast<UPanelWidget>(Widget))
	{
		int32 DescendantIndex = WidgetTree->FindChildIndex(WidgetAsPanel, NewParentAsWidget);
		if (DescendantIndex != INDEX_NONE)
		{
			return FECACommandResult::Error(FString::Printf(TEXT("Circular reparenting detected: '%s' is a descendant of '%s'"), *NewParentName, *WidgetName));
		}
	}

	// Capture old parent info for the response
	int32 OldIndex = INDEX_NONE;
	UPanelWidget* OldParent = WidgetTree->FindWidgetParent(Widget, OldIndex);
	FString OldParentName = OldParent ? OldParent->GetName() : TEXT("[root]");

	// Perform the reparent
	// AddChild internally calls RemoveFromParent, creating a new slot
	UPanelSlot* NewSlot = nullptr;
	if (InsertIndex >= 0)
	{
		NewSlot = NewParent->InsertChildAt(InsertIndex, Widget);
	}
	else
	{
		NewSlot = NewParent->AddChild(Widget);
	}

	if (!NewSlot)
	{
		return FECACommandResult::Error(TEXT("Failed to add widget to new parent. The widget may have been left in a detached state."));
	}

	int32 NewIndex = NewParent->GetChildIndex(Widget);

	// Ensure all widgets have GUIDs, then mark blueprint as modified
	EnsureAllWidgetGuids(WidgetBlueprint);
	FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(WidgetBlueprint);

	// Build result
	TSharedPtr<FJsonObject> Result = MakeResult();
	Result->SetStringField(TEXT("widget"), WidgetName);
	Result->SetStringField(TEXT("old_parent"), OldParentName);
	Result->SetNumberField(TEXT("old_index"), OldIndex);
	Result->SetStringField(TEXT("new_parent"), NewParentName);
	Result->SetNumberField(TEXT("new_index"), NewIndex);
	Result->SetStringField(TEXT("warning"), TEXT("Slot properties (padding, alignment, size rule) were reset to defaults. Use set_slot_property to re-apply if needed."));
	return FECACommandResult::Success(Result);
}

//------------------------------------------------------------------------------
// SetSlotProperty
//------------------------------------------------------------------------------

FECACommandResult FECACommand_SetSlotProperty::Execute(const TSharedPtr<FJsonObject>& Params)
{
	// Parse required parameters
	FString WidgetPath;
	if (!GetStringParam(Params, TEXT("widget_path"), WidgetPath))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: widget_path"));
	}

	FString WidgetName;
	if (!GetStringParam(Params, TEXT("widget_name"), WidgetName))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: widget_name"));
	}

	// Load the Widget Blueprint
	UWidgetBlueprint* WidgetBlueprint = LoadWidgetBlueprintFromPath(WidgetPath);
	if (!WidgetBlueprint)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Widget Blueprint not found: %s"), *WidgetPath));
	}

	UWidgetTree* WidgetTree = WidgetBlueprint->WidgetTree;
	if (!WidgetTree)
	{
		return FECACommandResult::Error(TEXT("Widget Blueprint has no widget tree"));
	}

	// Find the widget
	UWidget* Widget = WidgetTree->FindWidget(FName(*WidgetName));
	if (!Widget)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Widget not found: %s"), *WidgetName));
	}

	// Get the widget's slot
	UPanelSlot* Slot = Widget->Slot;
	if (!Slot)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Widget '%s' has no slot (it may be the root widget or detached)"), *WidgetName));
	}

	// Track what we set
	TArray<FString> PropertiesSet;
	TArray<FString> Warnings;
	FString SlotTypeName = Slot->GetClass()->GetName();

	// Use UE reflection to set slot properties uniformly across all slot types.
	// This replaces per-type cast chains for UOverlaySlot, UVerticalBoxSlot,
	// UHorizontalBoxSlot, USizeBoxSlot, UBorderSlot, UStackBoxSlot, etc.
	// All these slots expose Padding, HorizontalAlignment, and VerticalAlignment
	// as UPROPERTYs with the same names and types.
	//
	// Ideally UPanelSlot itself would expose virtual setters for these common
	// properties, but until that engine change happens, reflection works reliably.

	// Parse and apply padding
	const TSharedPtr<FJsonObject>* PaddingObj = nullptr;
	if (Params->TryGetObjectField(TEXT("padding"), PaddingObj) && PaddingObj)
	{
		FMargin Padding = ParsePadding(*PaddingObj);
		FStructProperty* Prop = CastField<FStructProperty>(Slot->GetClass()->FindPropertyByName(TEXT("Padding")));
		if (Prop && Prop->Struct == TBaseStructure<FMargin>::Get())
		{
			*Prop->ContainerPtrToValuePtr<FMargin>(Slot) = Padding;
			Slot->SynchronizeProperties();
			PropertiesSet.Add(TEXT("padding"));
		}
		else
		{
			if (Prop)
			{
				UE_LOG(LogTemp, Warning, TEXT("ECABridge: Slot '%s' has a Padding property but it is not FMargin (struct: %s). Skipping."), *SlotTypeName, *Prop->Struct->GetName());
			}
			Warnings.Add(FString::Printf(TEXT("padding is not supported on slot type: %s"), *SlotTypeName));
		}
	}

	// Parse and apply horizontal alignment
	FString HAlignStr;
	if (GetStringParam(Params, TEXT("horizontal_alignment"), HAlignStr, false))
	{
		EHorizontalAlignment HAlign = ParseHorizontalAlignment(HAlignStr);
		FProperty* Prop = Slot->GetClass()->FindPropertyByName(TEXT("HorizontalAlignment"));
		if (Prop && Prop->GetSize() == sizeof(TEnumAsByte<EHorizontalAlignment>))
		{
			*Prop->ContainerPtrToValuePtr<TEnumAsByte<EHorizontalAlignment>>(Slot) = HAlign;
			Slot->SynchronizeProperties();
			PropertiesSet.Add(TEXT("horizontal_alignment"));
		}
		else
		{
			if (Prop)
			{
				UE_LOG(LogTemp, Warning, TEXT("ECABridge: Slot '%s' has HorizontalAlignment property but unexpected size %d (expected %d). Skipping."), *SlotTypeName, Prop->GetSize(), (int32)sizeof(TEnumAsByte<EHorizontalAlignment>));
			}
			Warnings.Add(FString::Printf(TEXT("horizontal_alignment is not supported on slot type: %s"), *SlotTypeName));
		}
	}

	// Parse and apply vertical alignment
	FString VAlignStr;
	if (GetStringParam(Params, TEXT("vertical_alignment"), VAlignStr, false))
	{
		EVerticalAlignment VAlign = ParseVerticalAlignment(VAlignStr);
		FProperty* Prop = Slot->GetClass()->FindPropertyByName(TEXT("VerticalAlignment"));
		if (Prop && Prop->GetSize() == sizeof(TEnumAsByte<EVerticalAlignment>))
		{
			*Prop->ContainerPtrToValuePtr<TEnumAsByte<EVerticalAlignment>>(Slot) = VAlign;
			Slot->SynchronizeProperties();
			PropertiesSet.Add(TEXT("vertical_alignment"));
		}
		else
		{
			if (Prop)
			{
				UE_LOG(LogTemp, Warning, TEXT("ECABridge: Slot '%s' has VerticalAlignment property but unexpected size %d (expected %d). Skipping."), *SlotTypeName, Prop->GetSize(), (int32)sizeof(TEnumAsByte<EVerticalAlignment>));
			}
			Warnings.Add(FString::Printf(TEXT("vertical_alignment is not supported on slot type: %s"), *SlotTypeName));
		}
	}

	// Parse and apply size rule (only VBox/HBox/StackBox slots have a Size property)
	FString SizeRuleStr;
	if (GetStringParam(Params, TEXT("size_rule"), SizeRuleStr, false))
	{
		double SizeValue = 1.0;
		GetFloatParam(Params, TEXT("size_value"), SizeValue, false);

		bool bValidSizeRule = true;
		FSlateChildSize SlateSize;
		if (SizeRuleStr.Equals(TEXT("Auto"), ESearchCase::IgnoreCase))
		{
			SlateSize = FSlateChildSize(ESlateSizeRule::Automatic);
		}
		else if (SizeRuleStr.Equals(TEXT("Fill"), ESearchCase::IgnoreCase))
		{
			SlateSize = FSlateChildSize(ESlateSizeRule::Fill);
			SlateSize.Value = SizeValue;
		}
		else
		{
			Warnings.Add(FString::Printf(TEXT("Unknown size_rule: '%s'. Use 'Auto' or 'Fill'."), *SizeRuleStr));
			bValidSizeRule = false;
		}

		if (bValidSizeRule)
		{
			FStructProperty* Prop = CastField<FStructProperty>(Slot->GetClass()->FindPropertyByName(TEXT("Size")));
			if (Prop && Prop->Struct == FSlateChildSize::StaticStruct())
			{
				*Prop->ContainerPtrToValuePtr<FSlateChildSize>(Slot) = SlateSize;
				Slot->SynchronizeProperties();
				PropertiesSet.Add(TEXT("size_rule"));
			}
			else
			{
				if (Prop)
				{
					UE_LOG(LogTemp, Warning, TEXT("ECABridge: Slot '%s' has a Size property but it is not FSlateChildSize (struct: %s). Skipping."), *SlotTypeName, *Prop->Struct->GetName());
				}
				Warnings.Add(FString::Printf(TEXT("size_rule is not supported on slot type: %s"), *SlotTypeName));
			}
		}
	}

	if (PropertiesSet.Num() == 0 && Warnings.Num() == 0)
	{
		return FECACommandResult::Error(TEXT("No slot properties were specified. Provide at least one of: padding, horizontal_alignment, vertical_alignment, size_rule"));
	}

	// Mark blueprint as modified (not structurally - no tree changes, just property values)
	FBlueprintEditorUtils::MarkBlueprintAsModified(WidgetBlueprint);

	// Build result
	TSharedPtr<FJsonObject> Result = MakeResult();
	Result->SetStringField(TEXT("widget"), WidgetName);
	Result->SetStringField(TEXT("slot_type"), SlotTypeName);

	TArray<TSharedPtr<FJsonValue>> SetArray;
	for (const FString& Prop : PropertiesSet)
	{
		SetArray.Add(MakeShared<FJsonValueString>(Prop));
	}
	Result->SetArrayField(TEXT("properties_set"), SetArray);

	if (Warnings.Num() > 0)
	{
		TArray<TSharedPtr<FJsonValue>> WarnArray;
		for (const FString& Warn : Warnings)
		{
			WarnArray.Add(MakeShared<FJsonValueString>(Warn));
		}
		Result->SetArrayField(TEXT("warnings"), WarnArray);
	}

	return FECACommandResult::Success(Result);
}

//------------------------------------------------------------------------------
// SetWidgetProperty
//------------------------------------------------------------------------------

FECACommandResult FECACommand_SetWidgetProperty::Execute(const TSharedPtr<FJsonObject>& Params)
{
	// Parse required parameters
	FString WidgetPath;
	if (!GetStringParam(Params, TEXT("widget_path"), WidgetPath))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: widget_path"));
	}

	FString WidgetName;
	if (!GetStringParam(Params, TEXT("widget_name"), WidgetName))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: widget_name"));
	}

	const TSharedPtr<FJsonObject>* PropertiesObjPtr = nullptr;
	if (!Params->TryGetObjectField(TEXT("properties"), PropertiesObjPtr) || !PropertiesObjPtr || !PropertiesObjPtr->IsValid())
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: properties (must be a JSON object)"));
	}
	const TSharedPtr<FJsonObject>& Properties = *PropertiesObjPtr;

	// Load the Widget Blueprint
	UWidgetBlueprint* WidgetBlueprint = LoadWidgetBlueprintFromPath(WidgetPath);
	if (!WidgetBlueprint)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Widget Blueprint not found: %s"), *WidgetPath));
	}

	UWidgetTree* WidgetTree = WidgetBlueprint->WidgetTree;
	if (!WidgetTree)
	{
		return FECACommandResult::Error(TEXT("Widget Blueprint has no widget tree"));
	}

	// Find the widget
	UWidget* Widget = WidgetTree->FindWidget(FName(*WidgetName));
	if (!Widget)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Widget not found: %s"), *WidgetName));
	}

	TArray<FString> PropertiesSet;
	TArray<FString> PropertiesSkipped;

	// Process each property — delegates to shared TrySetWidgetPropertyFromJson which handles
	// typed setter fast paths (Visibility, SizeBox, TextBlock, Spacer, Image) + reflection fallback.
	for (const auto& Pair : Properties->Values)
	{
		const FString PropName(*Pair.Key);
		const TSharedPtr<FJsonValue>& PropValue = Pair.Value;

		if (TrySetWidgetPropertyFromJson(Widget, PropName, PropValue))
		{
			PropertiesSet.Add(PropName);
		}
		else
		{
			FString WidgetClass = Widget->GetClass()->GetName();
			PropertiesSkipped.Add(FString::Printf(TEXT("%s (not supported on %s, no matching UPROPERTY found)"), *PropName, *WidgetClass));
		}
	}

	if (PropertiesSet.Num() == 0)
	{
		FString SkippedList;
		for (const FString& S : PropertiesSkipped)
		{
			if (!SkippedList.IsEmpty()) SkippedList += TEXT(", ");
			SkippedList += S;
		}
		return FECACommandResult::Error(FString::Printf(TEXT("No properties were applied. Skipped: %s"), *SkippedList));
	}

	// Mark blueprint as modified (not structurally - no tree changes, just property values)
	FBlueprintEditorUtils::MarkBlueprintAsModified(WidgetBlueprint);

	// Build result
	TSharedPtr<FJsonObject> Result = MakeResult();
	Result->SetStringField(TEXT("widget"), WidgetName);
	Result->SetStringField(TEXT("widget_class"), Widget->GetClass()->GetName());

	TArray<TSharedPtr<FJsonValue>> SetArray;
	for (const FString& Prop : PropertiesSet)
	{
		SetArray.Add(MakeShared<FJsonValueString>(Prop));
	}
	Result->SetArrayField(TEXT("properties_set"), SetArray);

	if (PropertiesSkipped.Num() > 0)
	{
		TArray<TSharedPtr<FJsonValue>> SkipArray;
		for (const FString& Skip : PropertiesSkipped)
		{
			SkipArray.Add(MakeShared<FJsonValueString>(Skip));
		}
		Result->SetArrayField(TEXT("properties_skipped"), SkipArray);
	}

	return FECACommandResult::Success(Result);
}

//------------------------------------------------------------------------------
// AddChildWidget
//------------------------------------------------------------------------------

FECACommandResult FECACommand_AddChildWidget::Execute(const TSharedPtr<FJsonObject>& Params)
{
	// Parse required parameters
	FString WidgetPath;
	if (!GetStringParam(Params, TEXT("widget_path"), WidgetPath))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: widget_path"));
	}

	FString ParentName;
	if (!GetStringParam(Params, TEXT("parent_name"), ParentName))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: parent_name"));
	}

	FString WidgetClassName;
	if (!GetStringParam(Params, TEXT("widget_class"), WidgetClassName))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: widget_class"));
	}

	FString WidgetName;
	if (!GetStringParam(Params, TEXT("widget_name"), WidgetName))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: widget_name"));
	}

	int32 InsertIndex = -1;
	GetIntParam(Params, TEXT("insert_index"), InsertIndex, false);

	// Load the Widget Blueprint
	UWidgetBlueprint* WidgetBlueprint = LoadWidgetBlueprintFromPath(WidgetPath);
	if (!WidgetBlueprint)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Widget Blueprint not found: %s"), *WidgetPath));
	}

	UWidgetTree* WidgetTree = WidgetBlueprint->WidgetTree;
	if (!WidgetTree)
	{
		return FECACommandResult::Error(TEXT("Widget Blueprint has no widget tree"));
	}

	// Find the parent widget
	UWidget* ParentAsWidget = WidgetTree->FindWidget(FName(*ParentName));
	if (!ParentAsWidget)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Parent widget not found: %s"), *ParentName));
	}

	UPanelWidget* Parent = Cast<UPanelWidget>(ParentAsWidget);
	if (!Parent)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Parent '%s' is not a panel widget and cannot accept children"), *ParentName));
	}

	if (!Parent->CanAddMoreChildren())
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Parent '%s' cannot accept more children (it is a %s which already has a child)"), *ParentName, *Parent->GetClass()->GetName()));
	}

	// Check for name collision
	if (WidgetTree->FindWidget(FName(*WidgetName)))
	{
		return FECACommandResult::Error(FString::Printf(TEXT("A widget named '%s' already exists in the tree"), *WidgetName));
	}

	// Find the widget class
	UClass* WidgetClass = FindWidgetClass(WidgetClassName);
	if (!WidgetClass)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Widget class not found: %s"), *WidgetClassName));
	}

	if (!WidgetClass->IsChildOf(UWidget::StaticClass()))
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Class '%s' is not a UWidget subclass"), *WidgetClassName));
	}

	// Construct the widget
	UWidget* NewWidget = WidgetTree->ConstructWidget<UWidget>(WidgetClass, FName(*WidgetName));
	if (!NewWidget)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Failed to construct widget of class: %s"), *WidgetClassName));
	}

	NewWidget->SetFlags(RF_Transactional);

	// Add to parent
	UPanelSlot* NewSlot = nullptr;
	if (InsertIndex >= 0)
	{
		NewSlot = Parent->InsertChildAt(InsertIndex, NewWidget);
	}
	else
	{
		NewSlot = Parent->AddChild(NewWidget);
	}

	if (!NewSlot)
	{
		WidgetTree->RemoveWidget(NewWidget);
		return FECACommandResult::Error(TEXT("Failed to add widget to parent"));
	}

	int32 ActualIndex = Parent->GetChildIndex(NewWidget);

	// Unless skip_compile is set, ensure GUIDs and recompile
	bool bSkipCompile = false;
	GetBoolParam(Params, TEXT("skip_compile"), bSkipCompile, false);
	if (!bSkipCompile)
	{
		EnsureAllWidgetGuids(WidgetBlueprint);
		FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(WidgetBlueprint);
	}
	else
	{
		WidgetBlueprint->MarkPackageDirty();
	}

	// Build result
	TSharedPtr<FJsonObject> Result = MakeResult();
	Result->SetStringField(TEXT("widget_name"), WidgetName);
	Result->SetStringField(TEXT("widget_class"), WidgetClass->GetName());
	Result->SetStringField(TEXT("parent"), ParentName);
	Result->SetNumberField(TEXT("index"), ActualIndex);
	return FECACommandResult::Success(Result);
}


//------------------------------------------------------------------------------
// CompileWidgetBlueprint
//------------------------------------------------------------------------------

FECACommandResult FECACommand_CompileWidgetBlueprint::Execute(const TSharedPtr<FJsonObject>& Params)
{
	FString WidgetPath;
	if (!GetStringParam(Params, TEXT("widget_path"), WidgetPath))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: widget_path"));
	}

	UWidgetBlueprint* WidgetBlueprint = LoadWidgetBlueprintFromPath(WidgetPath);
	if (!WidgetBlueprint)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Widget Blueprint not found: %s"), *WidgetPath));
	}

	EnsureAllWidgetGuids(WidgetBlueprint);
	FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(WidgetBlueprint);

	// Save the package to disk so changes aren't lost on editor close/crash
	bool bSaved = false;
	UPackage* Package = WidgetBlueprint->GetPackage();
	if (Package)
	{
		FString PackageFileName = FPackageName::LongPackageNameToFilename(
			Package->GetName(), FPackageName::GetAssetPackageExtension());
		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Standalone;
		bSaved = UPackage::SavePackage(Package, WidgetBlueprint, *PackageFileName, SaveArgs);
		if (bSaved)
		{
			UE_LOG(LogTemp, Log, TEXT("ECABridge: Saved %s"), *PackageFileName);
		}
		else
		{
			UE_LOG(LogTemp, Warning, TEXT("ECABridge: Failed to save %s"), *PackageFileName);
		}
	}

	TSharedPtr<FJsonObject> Result = MakeResult();
	Result->SetStringField(TEXT("widget_path"), WidgetPath);
	Result->SetBoolField(TEXT("compiled"), true);
	Result->SetBoolField(TEXT("saved"), bSaved);
	return FECACommandResult::Success(Result);
}

//------------------------------------------------------------------------------
// RemoveWidget
//------------------------------------------------------------------------------

FECACommandResult FECACommand_RemoveWidget::Execute(const TSharedPtr<FJsonObject>& Params)
{
	// Parse required parameters
	FString WidgetPath;
	if (!GetStringParam(Params, TEXT("widget_path"), WidgetPath))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: widget_path"));
	}

	FString WidgetName;
	if (!GetStringParam(Params, TEXT("widget_name"), WidgetName))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: widget_name"));
	}

	// Load the Widget Blueprint
	UWidgetBlueprint* WidgetBlueprint = LoadWidgetBlueprintFromPath(WidgetPath);
	if (!WidgetBlueprint)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Widget Blueprint not found: %s"), *WidgetPath));
	}

	UWidgetTree* WidgetTree = WidgetBlueprint->WidgetTree;
	if (!WidgetTree)
	{
		return FECACommandResult::Error(TEXT("Widget Blueprint has no widget tree"));
	}

	// Find the widget
	UWidget* Widget = WidgetTree->FindWidget(FName(*WidgetName));
	if (!Widget)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Widget not found: %s"), *WidgetName));
	}

	// Don't allow removing the root widget
	if (Widget == WidgetTree->RootWidget)
	{
		return FECACommandResult::Error(TEXT("Cannot remove the root widget. Use wrap_widget to replace the root, or clear the entire tree."));
	}

	// Count descendants for the response
	int32 DescendantCount = 0;
	FString WidgetClass = Widget->GetClass()->GetName();
	UPanelWidget* Parent = Cast<UPanelWidget>(Widget->GetParent());
	FString ParentName = Parent ? Parent->GetName() : TEXT("[unknown]");

	if (UPanelWidget* WidgetAsPanel = Cast<UPanelWidget>(Widget))
	{
		TArray<UWidget*> Descendants;
		WidgetTree->GetChildWidgets(Widget, Descendants);
		DescendantCount = Descendants.Num();
	}

	// RemoveWidget handles detaching from parent and recursive cleanup
	WidgetTree->RemoveWidget(Widget);

	// Ensure all remaining widgets have GUIDs, then mark blueprint as modified
	EnsureAllWidgetGuids(WidgetBlueprint);
	FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(WidgetBlueprint);

	// Build result
	TSharedPtr<FJsonObject> Result = MakeResult();
	Result->SetStringField(TEXT("removed_widget"), WidgetName);
	Result->SetStringField(TEXT("widget_class"), WidgetClass);
	Result->SetStringField(TEXT("parent"), ParentName);
	Result->SetNumberField(TEXT("descendants_removed"), DescendantCount);
	return FECACommandResult::Success(Result);
}


//------------------------------------------------------------------------------
// SetImageBrush
//------------------------------------------------------------------------------

static bool ParseDrawType(const FString& Value, TEnumAsByte<ESlateBrushDrawType::Type>& OutType)
{
	if (Value.Equals(TEXT("Box"), ESearchCase::IgnoreCase))        { OutType = ESlateBrushDrawType::Box;       return true; }
	if (Value.Equals(TEXT("Border"), ESearchCase::IgnoreCase))     { OutType = ESlateBrushDrawType::Border;    return true; }
	if (Value.Equals(TEXT("Image"), ESearchCase::IgnoreCase))      { OutType = ESlateBrushDrawType::Image;     return true; }
	if (Value.Equals(TEXT("RoundedBox"), ESearchCase::IgnoreCase)) { OutType = ESlateBrushDrawType::RoundedBox;return true; }
	if (Value.Equals(TEXT("None"), ESearchCase::IgnoreCase))       { OutType = ESlateBrushDrawType::NoDrawType;return true; }
	return false;
}

static bool ParseTileType(const FString& Value, TEnumAsByte<ESlateBrushTileType::Type>& OutType)
{
	if (Value.Equals(TEXT("Horizontal"), ESearchCase::IgnoreCase)) { OutType = ESlateBrushTileType::Horizontal; return true; }
	if (Value.Equals(TEXT("Vertical"), ESearchCase::IgnoreCase))   { OutType = ESlateBrushTileType::Vertical;   return true; }
	if (Value.Equals(TEXT("Both"), ESearchCase::IgnoreCase))       { OutType = ESlateBrushTileType::Both;        return true; }
	if (Value.Equals(TEXT("NoTile"), ESearchCase::IgnoreCase))     { OutType = ESlateBrushTileType::NoTile;      return true; }
	return false;
}

static bool ParseMirrorType(const FString& Value, TEnumAsByte<ESlateBrushMirrorType::Type>& OutType)
{
	if (Value.Equals(TEXT("Horizontal"), ESearchCase::IgnoreCase)) { OutType = ESlateBrushMirrorType::Horizontal; return true; }
	if (Value.Equals(TEXT("Vertical"), ESearchCase::IgnoreCase))   { OutType = ESlateBrushMirrorType::Vertical;   return true; }
	if (Value.Equals(TEXT("Both"), ESearchCase::IgnoreCase))       { OutType = ESlateBrushMirrorType::Both;        return true; }
	if (Value.Equals(TEXT("NoMirror"), ESearchCase::IgnoreCase))   { OutType = ESlateBrushMirrorType::NoMirror;   return true; }
	return false;
}


FECACommandResult FECACommand_SetImageBrush::Execute(const TSharedPtr<FJsonObject>& Params)
{
	FString WidgetPath;
	if (!GetStringParam(Params, TEXT("widget_path"), WidgetPath))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: widget_path"));
	}

	FString WidgetName;
	if (!GetStringParam(Params, TEXT("widget_name"), WidgetName))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: widget_name"));
	}

	// Load the Widget Blueprint
	UWidgetBlueprint* WidgetBlueprint = LoadWidgetBlueprintFromPath(WidgetPath);
	if (!WidgetBlueprint)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Widget Blueprint not found: %s"), *WidgetPath));
	}

	UWidgetTree* WidgetTree = WidgetBlueprint->WidgetTree;
	if (!WidgetTree)
	{
		return FECACommandResult::Error(TEXT("Widget Blueprint has no widget tree"));
	}

	UWidget* Widget = WidgetTree->FindWidget(FName(*WidgetName));
	if (!Widget)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Widget not found: %s"), *WidgetName));
	}

	UImage* Image = Cast<UImage>(Widget);
	if (!Image)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Widget '%s' is not an Image (class: %s)"), *WidgetName, *Widget->GetClass()->GetName()));
	}

	TArray<FString> PropertiesSet;

	// Pre-check: at least one property key must be present before we Modify() anything.
	// This avoids phantom undo entries when the caller provides no optional parameters.
	const TArray<FString> KnownProps = {
		TEXT("asset_path"), TEXT("tint"), TEXT("image_size"),
		TEXT("draw_as"), TEXT("tiling"), TEXT("mirroring"), TEXT("margin"), TEXT("outline")
	};
	bool bAnyPropPresent = false;
	for (const FString& Key : KnownProps)
	{
		if (Params->HasField(Key)) { bAnyPropPresent = true; break; }
	}
	if (!bAnyPropPresent)
	{
		return FECACommandResult::Error(TEXT("No properties specified. Provide at least one of: asset_path, tint, image_size, draw_as, tiling, mirroring, margin, outline"));
	}

	// Pre-validate asset_path before calling Modify() — avoid phantom undo entries on load failure
	UObject* Asset = nullptr;
	FString AssetPath;
	bool bHasAssetPath = GetStringParam(Params, TEXT("asset_path"), AssetPath, false);
	if (bHasAssetPath)
	{
		Asset = LoadObject<UObject>(nullptr, *AssetPath);
		if (!Asset)
		{
			return FECACommandResult::Error(FString::Printf(TEXT("Could not load asset: %s"), *AssetPath));
		}
	}

	// Pre-validate enum strings before Modify() — consistent with asset_path validation above.
	// Returns early without touching the undo stack if any enum value is unrecognized.
	FString DrawAsStr, TilingStr, MirroringStr;
	TEnumAsByte<ESlateBrushDrawType::Type>  DrawAsVal;
	TEnumAsByte<ESlateBrushTileType::Type>  TilingVal;
	TEnumAsByte<ESlateBrushMirrorType::Type> MirroringVal;
	if (GetStringParam(Params, TEXT("draw_as"), DrawAsStr, false) && !ParseDrawType(DrawAsStr, DrawAsVal))
	{
		return FECACommandResult::Error(FString::Printf(
			TEXT("Invalid draw_as: '%s'. Valid: Image, Box, Border, RoundedBox, None"), *DrawAsStr));
	}
	if (GetStringParam(Params, TEXT("tiling"), TilingStr, false) && !ParseTileType(TilingStr, TilingVal))
	{
		return FECACommandResult::Error(FString::Printf(
			TEXT("Invalid tiling: '%s'. Valid: NoTile, Horizontal, Vertical, Both"), *TilingStr));
	}
	if (GetStringParam(Params, TEXT("mirroring"), MirroringStr, false) && !ParseMirrorType(MirroringStr, MirroringVal))
	{
		return FECACommandResult::Error(FString::Printf(
			TEXT("Invalid mirroring: '%s'. Valid: NoMirror, Horizontal, Vertical, Both"), *MirroringStr));
	}
	// rounding_type (inside outline object) — pre-validate if present
	const TSharedPtr<FJsonObject>* OutlinePreCheck = nullptr;
	if (Params->TryGetObjectField(TEXT("outline"), OutlinePreCheck) && OutlinePreCheck && OutlinePreCheck->IsValid())
	{
		FString RoundingStr;
		if ((*OutlinePreCheck)->TryGetStringField(TEXT("rounding_type"), RoundingStr))
		{
			if (!RoundingStr.Equals(TEXT("HalfHeight"), ESearchCase::IgnoreCase) &&
				!RoundingStr.Equals(TEXT("FixedRadius"), ESearchCase::IgnoreCase))
			{
				return FECACommandResult::Error(FString::Printf(
					TEXT("Invalid rounding_type: '%s'. Valid: HalfHeight, FixedRadius"), *RoundingStr));
			}
		}
	}

	// Modify() BEFORE any mutations — records pre-change state for undo.
	// All validatable inputs (asset path + enum strings) are pre-checked above
	// so no phantom undo entries are created on invalid input.
	Image->Modify();
	WidgetBlueprint->Modify();

	// --- Resource (optional — omit to modify brush properties without changing the image) ---
	if (bHasAssetPath && Asset)
	{

		bool bMatchSize = false;
		Params->TryGetBoolField(TEXT("match_size"), bMatchSize);

		if (UMaterialInterface* Material = Cast<UMaterialInterface>(Asset))
		{
			Image->SetBrushFromMaterial(Material);
		}
		else if (UTexture2D* Texture = Cast<UTexture2D>(Asset))
		{
			Image->SetBrushFromTexture(Texture, bMatchSize);
		}
		else
		{
			Image->SetBrushResourceObject(Asset);
		}
		PropertiesSet.Add(TEXT("asset_path"));
	}

	// --- Tint color ---
	const TSharedPtr<FJsonObject>* TintObj = nullptr;
	if (Params->TryGetObjectField(TEXT("tint"), TintObj) && TintObj && TintObj->IsValid())
	{
		double R = 1, G = 1, B = 1, A = 1;
		(*TintObj)->TryGetNumberField(TEXT("r"), R);
		(*TintObj)->TryGetNumberField(TEXT("g"), G);
		(*TintObj)->TryGetNumberField(TEXT("b"), B);
		(*TintObj)->TryGetNumberField(TEXT("a"), A);
		Image->SetBrushTintColor(FSlateColor(FLinearColor(R, G, B, A)));
		PropertiesSet.Add(TEXT("tint"));
	}

	// --- Image size ---
	const TSharedPtr<FJsonObject>* SizeObj = nullptr;
	if (Params->TryGetObjectField(TEXT("image_size"), SizeObj) && SizeObj && SizeObj->IsValid())
	{
		double W = 0, H = 0;
		(*SizeObj)->TryGetNumberField(TEXT("x"), W);
		(*SizeObj)->TryGetNumberField(TEXT("y"), H);
		Image->SetDesiredSizeOverride(FVector2D(W, H));
		PropertiesSet.Add(TEXT("image_size"));
	}

	// --- Brush struct properties (draw type, tiling, mirroring, margin, outline) ---
	// Copy brush AFTER the asset block so the ResourceObject set by SetBrushFromTexture/SetBrushFromMaterial
	// is captured in ModifiedBrush before we apply structural changes. Otherwise SetBrush() would
	// overwrite the resource with the stale pre-asset copy.
	bool bBrushModified = false;
	FSlateBrush ModifiedBrush = Image->GetBrush();

	if (!DrawAsStr.IsEmpty())
	{
		ModifiedBrush.DrawAs = DrawAsVal;
		PropertiesSet.Add(TEXT("draw_as"));
		bBrushModified = true;
	}

	if (!TilingStr.IsEmpty())
	{
		ModifiedBrush.Tiling = TilingVal;
		PropertiesSet.Add(TEXT("tiling"));
		bBrushModified = true;
	}

	if (!MirroringStr.IsEmpty())
	{
		ModifiedBrush.Mirroring = MirroringVal;
		PropertiesSet.Add(TEXT("mirroring"));
		bBrushModified = true;
	}

	const TSharedPtr<FJsonObject>* MarginObj = nullptr;
	if (Params->TryGetObjectField(TEXT("margin"), MarginObj) && MarginObj && MarginObj->IsValid())
	{
		double Left = 0, Top = 0, Right = 0, Bottom = 0;
		(*MarginObj)->TryGetNumberField(TEXT("left"), Left);
		(*MarginObj)->TryGetNumberField(TEXT("top"), Top);
		(*MarginObj)->TryGetNumberField(TEXT("right"), Right);
		(*MarginObj)->TryGetNumberField(TEXT("bottom"), Bottom);
		ModifiedBrush.Margin = FMargin(Left, Top, Right, Bottom);
		PropertiesSet.Add(TEXT("margin"));
		bBrushModified = true;
	}

	const TSharedPtr<FJsonObject>* OutlineObj = nullptr;
	if (Params->TryGetObjectField(TEXT("outline"), OutlineObj) && OutlineObj && OutlineObj->IsValid())
	{
		FSlateBrushOutlineSettings& Outline = ModifiedBrush.OutlineSettings;

		double Radius = 0;
		if ((*OutlineObj)->TryGetNumberField(TEXT("corner_radius"), Radius))
		{
			Outline.CornerRadii = FVector4(Radius, Radius, Radius, Radius);
		}

		const TSharedPtr<FJsonObject>* RadiiObj = nullptr;
		if ((*OutlineObj)->TryGetObjectField(TEXT("corner_radii"), RadiiObj) && RadiiObj && RadiiObj->IsValid())
		{
			double TL = 0, TR = 0, BR = 0, BL = 0;
			(*RadiiObj)->TryGetNumberField(TEXT("top_left"), TL);
			(*RadiiObj)->TryGetNumberField(TEXT("top_right"), TR);
			(*RadiiObj)->TryGetNumberField(TEXT("bottom_right"), BR);
			(*RadiiObj)->TryGetNumberField(TEXT("bottom_left"), BL);
			Outline.CornerRadii = FVector4(TL, TR, BR, BL);
		}

		const TSharedPtr<FJsonObject>* OutColorObj = nullptr;
		if ((*OutlineObj)->TryGetObjectField(TEXT("color"), OutColorObj) && OutColorObj && OutColorObj->IsValid())
		{
			double R = 1, G = 1, B = 1, A = 1;
			(*OutColorObj)->TryGetNumberField(TEXT("r"), R);
			(*OutColorObj)->TryGetNumberField(TEXT("g"), G);
			(*OutColorObj)->TryGetNumberField(TEXT("b"), B);
			(*OutColorObj)->TryGetNumberField(TEXT("a"), A);
			Outline.Color = FSlateColor(FLinearColor(R, G, B, A));
		}

		double Width = 0;
		if ((*OutlineObj)->TryGetNumberField(TEXT("width"), Width))
		{
			Outline.Width = static_cast<float>(Width);
		}

		FString RoundingStr;
		if (GetStringParam(*OutlineObj, TEXT("rounding_type"), RoundingStr, false))
		{
			if (RoundingStr.Equals(TEXT("HalfHeight"), ESearchCase::IgnoreCase))
			{
				Outline.RoundingType = ESlateBrushRoundingType::HalfHeightRadius;
			}
			else if (RoundingStr.Equals(TEXT("FixedRadius"), ESearchCase::IgnoreCase))
			{
				Outline.RoundingType = ESlateBrushRoundingType::FixedRadius;
			}
			else
			{
				return FECACommandResult::Error(FString::Printf(
					TEXT("Invalid rounding_type: '%s'. Valid: HalfHeight, FixedRadius"), *RoundingStr));
			}
		}

		PropertiesSet.Add(TEXT("outline"));
		bBrushModified = true;
	}

	if (bBrushModified)
	{
		Image->SetBrush(ModifiedBrush);
	}

	FBlueprintEditorUtils::MarkBlueprintAsModified(WidgetBlueprint);

	TSharedPtr<FJsonObject> Result = MakeResult();
	Result->SetStringField(TEXT("widget"), WidgetName);
	TArray<TSharedPtr<FJsonValue>> SetArray;
	for (const FString& Prop : PropertiesSet)
	{
		SetArray.Add(MakeShared<FJsonValueString>(Prop));
	}
	Result->SetArrayField(TEXT("properties_set"), SetArray);
	return FECACommandResult::Success(Result);
}

//------------------------------------------------------------------------------
// SetPostBufferUpdateConfig
//------------------------------------------------------------------------------

FECACommandResult FECACommand_SetPostBufferUpdateConfig::Execute(const TSharedPtr<FJsonObject>& Params)
{
	FString WidgetPath;
	if (!GetStringParam(Params, TEXT("widget_path"), WidgetPath))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: widget_path"));
	}

	FString WidgetName;
	if (!GetStringParam(Params, TEXT("widget_name"), WidgetName))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: widget_name"));
	}

	const TArray<TSharedPtr<FJsonValue>>* BuffersArray = nullptr;
	if (!GetArrayParam(Params, TEXT("buffers"), BuffersArray))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: buffers (array of buffer indices 0-4)"));
	}

	// Load the Widget Blueprint
	UWidgetBlueprint* WidgetBlueprint = LoadWidgetBlueprintFromPath(WidgetPath);
	if (!WidgetBlueprint)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Widget Blueprint not found: %s"), *WidgetPath));
	}

	UWidgetTree* WidgetTree = WidgetBlueprint->WidgetTree;
	if (!WidgetTree)
	{
		return FECACommandResult::Error(TEXT("Widget Blueprint has no widget tree"));
	}

	// Find the widget
	UWidget* Widget = WidgetTree->FindWidget(FName(*WidgetName));
	if (!Widget)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Widget not found: %s"), *WidgetName));
	}

	UPostBufferUpdate* PostBuffer = Cast<UPostBufferUpdate>(Widget);
	if (!PostBuffer)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Widget '%s' is not a PostBufferUpdate (class: %s)"), *WidgetName, *Widget->GetClass()->GetName()));
	}

	// Parse optional blur strength
	double BlurStrength = -1.0;
	bool bHasBlurStrength = false;
	if (Params->TryGetNumberField(TEXT("blur_strength"), BlurStrength))
	{
		if (BlurStrength <= 0.0)
		{
			return FECACommandResult::Error(FString::Printf(TEXT("blur_strength must be positive (got %f)"), BlurStrength));
		}
		bHasBlurStrength = true;
	}

	// Map of valid buffer indices to enum values
	static const ESlatePostRT BufferEnumValues[] = {
		ESlatePostRT::ESlatePostRT_0,
		ESlatePostRT::ESlatePostRT_1,
		ESlatePostRT::ESlatePostRT_2,
		ESlatePostRT::ESlatePostRT_3,
		ESlatePostRT::ESlatePostRT_4,
	};
	static_assert(UE_ARRAY_COUNT(BufferEnumValues) == 5, "BufferEnumValues size mismatch");

	// Modify() BEFORE NewObject loop — UPostBufferBlurUpdater instances are created inside the loop.
	// Calling Modify() first ensures the undo record encompasses their creation,
	// preventing orphaned UObjects on undo (same principle as CreateWidgetAnimation).
	PostBuffer->Modify();
	WidgetBlueprint->Modify();

	// Build UpdateBufferInfos
	TArray<FSlatePostBufferUpdateInfo> NewBufferInfos;
	TArray<TSharedPtr<FJsonValue>> BufferIndicesForResult;

	for (const TSharedPtr<FJsonValue>& BufferVal : *BuffersArray)
	{
		if (BufferVal->Type != EJson::Number)
		{
			return FECACommandResult::Error(TEXT("Each element in buffers array must be a number (0-4)"));
		}

		int32 BufferIndex = static_cast<int32>(BufferVal->AsNumber());
		if (BufferIndex < 0 || BufferIndex > 4)
		{
			return FECACommandResult::Error(FString::Printf(TEXT("Invalid buffer index: %d (must be 0-4)"), BufferIndex));
		}

		FSlatePostBufferUpdateInfo Info;
		Info.BufferToUpdate = BufferEnumValues[BufferIndex];

		// If blur strength specified, create a PostBufferBlurUpdater for each buffer
		if (bHasBlurStrength)
		{
			UPostBufferBlurUpdater* BlurUpdater = NewObject<UPostBufferBlurUpdater>(WidgetBlueprint);
			BlurUpdater->GaussianBlurStrength = static_cast<float>(BlurStrength);
			Info.PostParamUpdater = BlurUpdater;
		}

		NewBufferInfos.Add(Info);
		BufferIndicesForResult.Add(MakeShared<FJsonValueNumber>(BufferIndex));
	}

	// Apply via UE reflection — UpdateBufferInfos is private with AllowPrivateAccess
	FProperty* Prop = UPostBufferUpdate::StaticClass()->FindPropertyByName(TEXT("UpdateBufferInfos"));
	if (!Prop)
	{
		return FECACommandResult::Error(TEXT("Failed to find UpdateBufferInfos property via reflection"));
	}

	// Validate property type before casting — guards against engine version changes where
	// UpdateBufferInfos could have a different type despite matching the property name.
	FArrayProperty* ArrayProp = CastField<FArrayProperty>(Prop);
	if (!ArrayProp)
	{
		return FECACommandResult::Error(TEXT("UpdateBufferInfos property is not a TArray (engine version mismatch?)"));
	}
	FStructProperty* InnerProp = CastField<FStructProperty>(ArrayProp->Inner);
	if (!InnerProp || InnerProp->Struct != FSlatePostBufferUpdateInfo::StaticStruct())
	{
		return FECACommandResult::Error(TEXT("UpdateBufferInfos inner type is not FSlatePostBufferUpdateInfo (engine version mismatch?)"));
	}
	TArray<FSlatePostBufferUpdateInfo>* TargetArray = ArrayProp->ContainerPtrToValuePtr<TArray<FSlatePostBufferUpdateInfo>>(PostBuffer);
	const int32 BufferCount = NewBufferInfos.Num();
	*TargetArray = MoveTemp(NewBufferInfos);

	// Notify the object of the property change so any editor-time caching in UPostBufferUpdate is refreshed
	FPropertyChangedEvent PropChangedEvent(Prop, EPropertyChangeType::ValueSet);
	PostBuffer->PostEditChangeProperty(PropChangedEvent);

	FBlueprintEditorUtils::MarkBlueprintAsModified(WidgetBlueprint);

	// Build result
	TSharedPtr<FJsonObject> Result = MakeResult();
	Result->SetStringField(TEXT("widget"), WidgetName);
	Result->SetArrayField(TEXT("buffers_configured"), BufferIndicesForResult);
	if (BufferCount == 0)
	{
		Result->SetStringField(TEXT("note"), TEXT("Cleared all buffer configurations"));
	}
	if (bHasBlurStrength)
	{
		Result->SetNumberField(TEXT("blur_strength"), BlurStrength);
	}
	return FECACommandResult::Success(Result);
}

//------------------------------------------------------------------------------
// RenameWidget
//------------------------------------------------------------------------------

FECACommandResult FECACommand_RenameWidget::Execute(const TSharedPtr<FJsonObject>& Params)
{
	FString WidgetPath;
	if (!GetStringParam(Params, TEXT("widget_path"), WidgetPath))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: widget_path"));
	}

	FString WidgetName;
	if (!GetStringParam(Params, TEXT("widget_name"), WidgetName))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: widget_name"));
	}

	FString NewName;
	if (!GetStringParam(Params, TEXT("new_name"), NewName))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: new_name"));
	}

	UWidgetBlueprint* WidgetBlueprint = LoadWidgetBlueprintFromPath(WidgetPath);
	if (!WidgetBlueprint)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Widget Blueprint not found: %s"), *WidgetPath));
	}

	UWidgetTree* WidgetTree = WidgetBlueprint->WidgetTree;
	if (!WidgetTree)
	{
		return FECACommandResult::Error(TEXT("Widget Blueprint has no widget tree"));
	}

	UWidget* Widget = WidgetTree->FindWidget(FName(*WidgetName));
	if (!Widget)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Widget not found: %s"), *WidgetName));
	}

	const FName OldFName = Widget->GetFName();
	const FName NewFName(*NewName);

	// Reject if new name already taken
	if (WidgetTree->FindWidget(NewFName))
	{
		return FECACommandResult::Error(FString::Printf(TEXT("A widget named '%s' already exists in this Blueprint"), *NewName));
	}

	WidgetBlueprint->Modify();
	Widget->Modify();

	// Rename the widget object first — if this fails, abort before touching variable references
	if (!Widget->Rename(*NewName, nullptr, REN_DontCreateRedirectors))
	{
		return FECACommandResult::Error(FString::Printf(
			TEXT("Failed to rename widget object from '%s' to '%s' (invalid name or collision at UObject level)"),
			*WidgetName, *NewName));
	}

	// Update variable references in Blueprint graphs now that the rename succeeded
	WidgetBlueprint->OnVariableRenamed(OldFName, NewFName);

	// Keep WidgetVariableNameToGuidMap consistent: remove the old-name entry.
	// OnVariableRenamed updates graph references but does not clean up the stale map key.
	// EnsureAllWidgetGuids() then adds NewFName -> GUID so the compiler's ValidateAndFixUpVariableGuids
	// finds a valid entry for the renamed widget.
	WidgetBlueprint->WidgetVariableNameToGuidMap.Remove(OldFName);
	EnsureAllWidgetGuids(WidgetBlueprint);

	FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(WidgetBlueprint);

	TSharedPtr<FJsonObject> Result = MakeResult();
	Result->SetStringField(TEXT("widget_path"), WidgetPath);
	Result->SetStringField(TEXT("old_name"), WidgetName);
	Result->SetStringField(TEXT("new_name"), NewName);
	Result->SetBoolField(TEXT("success"), true);

	return FECACommandResult::Success(Result);
}

//------------------------------------------------------------------------------
// GetSlotProperty
//------------------------------------------------------------------------------

FECACommandResult FECACommand_GetSlotProperty::Execute(const TSharedPtr<FJsonObject>& Params)
{
	FString WidgetPath;
	if (!GetStringParam(Params, TEXT("widget_path"), WidgetPath))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: widget_path"));
	}

	FString WidgetName;
	if (!GetStringParam(Params, TEXT("widget_name"), WidgetName))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: widget_name"));
	}

	UWidgetBlueprint* WidgetBlueprint = LoadWidgetBlueprintFromPath(WidgetPath);
	if (!WidgetBlueprint)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Widget Blueprint not found: %s"), *WidgetPath));
	}

	UWidgetTree* WidgetTree = WidgetBlueprint->WidgetTree;
	if (!WidgetTree)
	{
		return FECACommandResult::Error(TEXT("Widget Blueprint has no widget tree"));
	}

	UWidget* Widget = WidgetTree->FindWidget(FName(*WidgetName));
	if (!Widget)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Widget not found: %s"), *WidgetName));
	}

	UPanelSlot* Slot = Widget->Slot;
	if (!Slot)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Widget '%s' has no slot (it may be the root widget)"), *WidgetName));
	}

	TSharedPtr<FJsonObject> Result = MakeResult();
	Result->SetStringField(TEXT("widget"), WidgetName);
	Result->SetStringField(TEXT("slot_type"), Slot->GetClass()->GetName());

	auto MarginToJson = [](const FMargin& M) -> TSharedPtr<FJsonObject>
	{
		TSharedPtr<FJsonObject> J = MakeShared<FJsonObject>();
		J->SetNumberField(TEXT("left"),   M.Left);
		J->SetNumberField(TEXT("top"),    M.Top);
		J->SetNumberField(TEXT("right"),  M.Right);
		J->SetNumberField(TEXT("bottom"), M.Bottom);
		return J;
	};

	auto HAlignStr = [](EHorizontalAlignment A) -> FString
	{
		switch (A)
		{
			case HAlign_Fill:   return TEXT("Fill");
			case HAlign_Left:   return TEXT("Left");
			case HAlign_Center: return TEXT("Center");
			case HAlign_Right:  return TEXT("Right");
			default:            return TEXT("Fill");
		}
	};

	auto VAlignStr = [](EVerticalAlignment A) -> FString
	{
		switch (A)
		{
			case VAlign_Fill:   return TEXT("Fill");
			case VAlign_Top:    return TEXT("Top");
			case VAlign_Center: return TEXT("Center");
			case VAlign_Bottom: return TEXT("Bottom");
			default:            return TEXT("Fill");
		}
	};

	if (UOverlaySlot* OverlayS = Cast<UOverlaySlot>(Slot))
	{
		Result->SetObjectField(TEXT("padding"),              MarginToJson(OverlayS->GetPadding()));
		Result->SetStringField(TEXT("horizontal_alignment"), HAlignStr(OverlayS->GetHorizontalAlignment()));
		Result->SetStringField(TEXT("vertical_alignment"),   VAlignStr(OverlayS->GetVerticalAlignment()));
	}
	else if (UVerticalBoxSlot* VBS = Cast<UVerticalBoxSlot>(Slot))
	{
		Result->SetObjectField(TEXT("padding"),              MarginToJson(VBS->GetPadding()));
		Result->SetStringField(TEXT("horizontal_alignment"), HAlignStr(VBS->GetHorizontalAlignment()));
		Result->SetStringField(TEXT("vertical_alignment"),   VAlignStr(VBS->GetVerticalAlignment()));
		Result->SetStringField(TEXT("size_rule"),   VBS->GetSize().SizeRule == ESlateSizeRule::Fill ? TEXT("Fill") : TEXT("Auto"));
		Result->SetNumberField(TEXT("size_value"),  VBS->GetSize().Value);
	}
	else if (UHorizontalBoxSlot* HBS = Cast<UHorizontalBoxSlot>(Slot))
	{
		Result->SetObjectField(TEXT("padding"),              MarginToJson(HBS->GetPadding()));
		Result->SetStringField(TEXT("horizontal_alignment"), HAlignStr(HBS->GetHorizontalAlignment()));
		Result->SetStringField(TEXT("vertical_alignment"),   VAlignStr(HBS->GetVerticalAlignment()));
		Result->SetStringField(TEXT("size_rule"),   HBS->GetSize().SizeRule == ESlateSizeRule::Fill ? TEXT("Fill") : TEXT("Auto"));
		Result->SetNumberField(TEXT("size_value"),  HBS->GetSize().Value);
	}
	else if (UStackBoxSlot* StackS = Cast<UStackBoxSlot>(Slot))
	{
		Result->SetObjectField(TEXT("padding"),              MarginToJson(StackS->GetPadding()));
		Result->SetStringField(TEXT("horizontal_alignment"), HAlignStr(StackS->GetHorizontalAlignment()));
		Result->SetStringField(TEXT("vertical_alignment"),   VAlignStr(StackS->GetVerticalAlignment()));
		Result->SetStringField(TEXT("size_rule"),             StackS->GetSize().SizeRule == ESlateSizeRule::Fill ? TEXT("Fill") : TEXT("Auto"));
		Result->SetNumberField(TEXT("size_value"),            StackS->GetSize().Value);
	}
	else if (USizeBoxSlot* SBS = Cast<USizeBoxSlot>(Slot))
	{
		Result->SetObjectField(TEXT("padding"),              MarginToJson(SBS->GetPadding()));
		Result->SetStringField(TEXT("horizontal_alignment"), HAlignStr(SBS->GetHorizontalAlignment()));
		Result->SetStringField(TEXT("vertical_alignment"),   VAlignStr(SBS->GetVerticalAlignment()));
	}
	else if (UCanvasPanelSlot* CanvasS = Cast<UCanvasPanelSlot>(Slot))
	{
		const FAnchorData& Layout = CanvasS->GetLayout();
		TSharedPtr<FJsonObject> OffJ = MakeShared<FJsonObject>();
		OffJ->SetNumberField(TEXT("left"),   Layout.Offsets.Left);
		OffJ->SetNumberField(TEXT("top"),    Layout.Offsets.Top);
		OffJ->SetNumberField(TEXT("right"),  Layout.Offsets.Right);
		OffJ->SetNumberField(TEXT("bottom"), Layout.Offsets.Bottom);
		Result->SetObjectField(TEXT("offsets"), OffJ);
		TSharedPtr<FJsonObject> AnchorJ = MakeShared<FJsonObject>();
		AnchorJ->SetNumberField(TEXT("min_x"), Layout.Anchors.Minimum.X);
		AnchorJ->SetNumberField(TEXT("min_y"), Layout.Anchors.Minimum.Y);
		AnchorJ->SetNumberField(TEXT("max_x"), Layout.Anchors.Maximum.X);
		AnchorJ->SetNumberField(TEXT("max_y"), Layout.Anchors.Maximum.Y);
		Result->SetObjectField(TEXT("anchors"), AnchorJ);
		TSharedPtr<FJsonObject> AlignJ = MakeShared<FJsonObject>();
		AlignJ->SetNumberField(TEXT("x"), Layout.Alignment.X);
		AlignJ->SetNumberField(TEXT("y"), Layout.Alignment.Y);
		Result->SetObjectField(TEXT("alignment"), AlignJ);
		Result->SetBoolField(TEXT("auto_size"), CanvasS->GetAutoSize());
		Result->SetNumberField(TEXT("z_order"),  CanvasS->GetZOrder());
	}
	else
	{
		// Generic: use reflection to read Padding, HAlign, VAlign if they exist (handles UBorderSlot and other unrecognized types)
		if (FStructProperty* PaddingProp = CastField<FStructProperty>(Slot->GetClass()->FindPropertyByName(TEXT("Padding"))))
		{
			if (FMargin* PaddingPtr = PaddingProp->ContainerPtrToValuePtr<FMargin>(Slot))
			{
				Result->SetObjectField(TEXT("padding"), MarginToJson(*PaddingPtr));
			}
		}
		if (FByteProperty* HProp = CastField<FByteProperty>(Slot->GetClass()->FindPropertyByName(TEXT("HorizontalAlignment"))))
		{
			Result->SetStringField(TEXT("horizontal_alignment"), HAlignStr(static_cast<EHorizontalAlignment>(HProp->GetPropertyValue_InContainer(Slot))));
		}
		if (FByteProperty* VProp = CastField<FByteProperty>(Slot->GetClass()->FindPropertyByName(TEXT("VerticalAlignment"))))
		{
			Result->SetStringField(TEXT("vertical_alignment"), VAlignStr(static_cast<EVerticalAlignment>(VProp->GetPropertyValue_InContainer(Slot))));
		}
		Result->SetStringField(TEXT("note"), FString::Printf(TEXT("Unrecognized slot type: %s"), *Slot->GetClass()->GetName()));
	}

	return FECACommandResult::Success(Result);
}

//------------------------------------------------------------------------------
// CreateWidgetAnimation
//------------------------------------------------------------------------------

FECACommandResult FECACommand_CreateWidgetAnimation::Execute(const TSharedPtr<FJsonObject>& Params)
{
	FString WidgetPath;
	if (!GetStringParam(Params, TEXT("widget_path"), WidgetPath))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: widget_path"));
	}

	FString AnimationName;
	if (!GetStringParam(Params, TEXT("animation_name"), AnimationName))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: animation_name"));
	}

	UWidgetBlueprint* WidgetBlueprint = LoadWidgetBlueprintFromPath(WidgetPath);
	if (!WidgetBlueprint)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Widget Blueprint not found: %s"), *WidgetPath));
	}

	// Check for duplicate name
	const FName AnimFName(*AnimationName);
	for (UWidgetAnimation* Existing : WidgetBlueprint->Animations)
	{
		if (Existing && Existing->GetFName() == AnimFName)
		{
			return FECACommandResult::Error(FString::Printf(TEXT("Animation '%s' already exists on this Widget Blueprint"), *AnimationName));
		}
	}

	// Modify() BEFORE NewObject so the undo record encompasses the object creation.
	// Without this, undo would remove NewAnim from Animations[] but leave the UObject
	// as an orphan in memory.
	WidgetBlueprint->Modify();

	// Create the animation object
	UWidgetAnimation* NewAnim = NewObject<UWidgetAnimation>(WidgetBlueprint, AnimFName, RF_Transactional | RF_Public);
	if (!NewAnim)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Failed to create animation '%s'"), *AnimationName));
	}

	NewAnim->MovieScene = NewObject<UMovieScene>(NewAnim, AnimFName, RF_Transactional | RF_Public);

	WidgetBlueprint->Animations.Add(NewAnim);
	FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(WidgetBlueprint);

	TSharedPtr<FJsonObject> Result = MakeResult();
	Result->SetStringField(TEXT("widget_path"), WidgetPath);
	Result->SetStringField(TEXT("animation_name"), AnimationName);
	Result->SetBoolField(TEXT("success"), true);

	return FECACommandResult::Success(Result);
}

REGISTER_ECA_COMMAND(FECACommand_CreateWidgetFromSpec)

//------------------------------------------------------------------------------
// CreateWidgetFromSpec — helpers
//------------------------------------------------------------------------------

/** Recursively add widgets from a spec array. Errors are accumulated in OutErrors; created widget names in OutCreatedNames.
 *  When ParentName is empty and no root widget exists yet, the first widget is assigned as WidgetBP->WidgetTree->RootWidget. */
static void CreateWidgetsFromSpec(
	UWidgetBlueprint* WidgetBP,
	const TArray<TSharedPtr<FJsonValue>>* WidgetDefs,
	const FString& ParentName,
	TArray<FString>& OutCreatedNames,
	TArray<FString>& OutErrors)
{
	if (!WidgetDefs) return;

	for (const TSharedPtr<FJsonValue>& DefVal : *WidgetDefs)
	{
		if (!DefVal.IsValid() || DefVal->Type != EJson::Object) continue;
		const TSharedPtr<FJsonObject>& Def = DefVal->AsObject();

		FString WidgetName, WidgetClass;
		Def->TryGetStringField(TEXT("name"), WidgetName);
		Def->TryGetStringField(TEXT("class"), WidgetClass);
		if (WidgetName.IsEmpty() || WidgetClass.IsEmpty())
		{
			OutErrors.Add(TEXT("Widget spec missing 'name' or 'class'"));
			continue;
		}

		bool bIsVariable = false;
		Def->TryGetBoolField(TEXT("is_variable"), bIsVariable);

		// Find widget class — uses the same resolution as add_child_widget,
		// which searches engine classes, then all loaded UWidget subclasses via
		// TObjectIterator. This correctly finds Blueprint Generated Classes (WBP_*_C).
		UClass* Class = FindWidgetClass(WidgetClass);
		if (!Class)
		{
			OutErrors.Add(FString::Printf(TEXT("Widget class not found: %s"), *WidgetClass));
			continue;
		}

		// Create widget in tree
		WidgetBP->Modify();
		WidgetBP->WidgetTree->Modify();
		UWidget* NewWidget = WidgetBP->WidgetTree->ConstructWidget<UWidget>(Class, FName(*WidgetName));
		if (!NewWidget)
		{
			OutErrors.Add(FString::Printf(TEXT("Failed to create widget: %s (%s)"), *WidgetName, *WidgetClass));
			continue;
		}
		NewWidget->bIsVariable = bIsVariable;
		NewWidget->SetFlags(RF_Transactional);

		// Add to parent (or set as root if ParentName is empty)
		if (!ParentName.IsEmpty())
		{
			UWidget* ParentWidget = WidgetBP->WidgetTree->FindWidget(FName(*ParentName));
			UPanelWidget* Panel = Cast<UPanelWidget>(ParentWidget);
			if (!Panel)
			{
				OutErrors.Add(FString::Printf(
					TEXT("Widget '%s': parent '%s' not found or is not a panel widget"),
					*WidgetName, *ParentName));
				WidgetBP->WidgetTree->RemoveWidget(NewWidget);
				continue;
			}

			// Use InsertChildAt to preserve child order from the spec
			double ChildIndexD = -1.0;
			Def->TryGetNumberField(TEXT("child_index"), ChildIndexD);
			int32 ChildIndex = (ChildIndexD >= 0) ? static_cast<int32>(ChildIndexD) : Panel->GetChildrenCount();
			UPanelSlot* Slot = Panel->InsertChildAt(ChildIndex, NewWidget);
			if (!Slot) Slot = Panel->AddChild(NewWidget); // fallback
			if (!Slot)
			{
				OutErrors.Add(FString::Printf(
					TEXT("Widget '%s': failed to add to panel"), *WidgetName));
				WidgetBP->WidgetTree->RemoveWidget(NewWidget);
				continue;
			}

			// Apply slot properties
			const TSharedPtr<FJsonObject>* SlotDef = nullptr;
			if (Slot && Def->TryGetObjectField(TEXT("slot"), SlotDef) && SlotDef && SlotDef->IsValid())
			{
				FString HAlign, VAlign, SizeRule;
				double SizeValue = 1.0, PadL = 0, PadT = 0, PadR = 0, PadB = 0;
				(*SlotDef)->TryGetStringField(TEXT("h_align"), HAlign);
				(*SlotDef)->TryGetStringField(TEXT("v_align"), VAlign);
				(*SlotDef)->TryGetStringField(TEXT("size_rule"), SizeRule);
				(*SlotDef)->TryGetNumberField(TEXT("size_value"), SizeValue);
				const TSharedPtr<FJsonObject>* PadObj = nullptr;
				if ((*SlotDef)->TryGetObjectField(TEXT("padding"), PadObj) && PadObj)
				{
					(*PadObj)->TryGetNumberField(TEXT("left"),   PadL);
					(*PadObj)->TryGetNumberField(TEXT("top"),    PadT);
					(*PadObj)->TryGetNumberField(TEXT("right"),  PadR);
					(*PadObj)->TryGetNumberField(TEXT("bottom"), PadB);
				}
				auto ApplyHA = [](const FString& S) -> EHorizontalAlignment {
					if (S == TEXT("Fill"))  return HAlign_Fill;
					if (S == TEXT("Left"))  return HAlign_Left;
					if (S == TEXT("Center")) return HAlign_Center;
					if (S == TEXT("Right")) return HAlign_Right;
					return HAlign_Fill;
				};
				auto ApplyVA = [](const FString& S) -> EVerticalAlignment {
					if (S == TEXT("Fill"))   return VAlign_Fill;
					if (S == TEXT("Top"))    return VAlign_Top;
					if (S == TEXT("Center")) return VAlign_Center;
					if (S == TEXT("Bottom")) return VAlign_Bottom;
					return VAlign_Fill;
				};
				FMargin Pad(PadL, PadT, PadR, PadB);
				bool bFill = SizeRule.Equals(TEXT("Fill"), ESearchCase::IgnoreCase);
				FSlateChildSize SlateSize(bFill ? ESlateSizeRule::Fill : ESlateSizeRule::Automatic);
				SlateSize.Value = static_cast<float>(SizeValue);

				if      (UOverlaySlot*      OvS  = Cast<UOverlaySlot>(Slot))      { OvS->SetPadding(Pad);  OvS->SetHorizontalAlignment(ApplyHA(HAlign)); OvS->SetVerticalAlignment(ApplyVA(VAlign)); }
				else if (UVerticalBoxSlot*   VbS  = Cast<UVerticalBoxSlot>(Slot))   { VbS->SetPadding(Pad);  VbS->SetHorizontalAlignment(ApplyHA(HAlign)); VbS->SetVerticalAlignment(ApplyVA(VAlign)); VbS->SetSize(SlateSize); }
				else if (UHorizontalBoxSlot* HbS  = Cast<UHorizontalBoxSlot>(Slot)) { HbS->SetPadding(Pad);  HbS->SetHorizontalAlignment(ApplyHA(HAlign)); HbS->SetVerticalAlignment(ApplyVA(VAlign)); HbS->SetSize(SlateSize); }
				else if (USizeBoxSlot*       SbS  = Cast<USizeBoxSlot>(Slot))       { SbS->SetPadding(Pad);  SbS->SetHorizontalAlignment(ApplyHA(HAlign)); SbS->SetVerticalAlignment(ApplyVA(VAlign)); }
				else if (UCanvasPanelSlot*   CpS  = Cast<UCanvasPanelSlot>(Slot))
				{
					const TSharedPtr<FJsonObject>* AnchorObj = nullptr;
					const TSharedPtr<FJsonObject>* OffsetObj  = nullptr;
					if ((*SlotDef)->TryGetObjectField(TEXT("anchors"), AnchorObj) && AnchorObj)
					{
						FAnchorData Layout;
						double MinX=0,MinY=0,MaxX=0,MaxY=0;
						(*AnchorObj)->TryGetNumberField(TEXT("min_x"), MinX);
						(*AnchorObj)->TryGetNumberField(TEXT("min_y"), MinY);
						(*AnchorObj)->TryGetNumberField(TEXT("max_x"), MaxX);
						(*AnchorObj)->TryGetNumberField(TEXT("max_y"), MaxY);
						Layout.Anchors = FAnchors(MinX, MinY, MaxX, MaxY);
						if ((*SlotDef)->TryGetObjectField(TEXT("offsets"), OffsetObj) && OffsetObj)
						{
							double OL=0,OT=0,OR=0,OB=0;
							(*OffsetObj)->TryGetNumberField(TEXT("left"),   OL);
							(*OffsetObj)->TryGetNumberField(TEXT("top"),    OT);
							(*OffsetObj)->TryGetNumberField(TEXT("right"),  OR);
							(*OffsetObj)->TryGetNumberField(TEXT("bottom"), OB);
							Layout.Offsets = FMargin(OL,OT,OR,OB);
						}
						CpS->SetLayout(Layout);
					}
				}
				Slot->SynchronizeProperties();
			}
		}
		else
		{
			// Root widget — only one root is supported; error if one already exists.
			// Destroy the just-created widget to avoid orphaning it in the tree.
			if (WidgetBP->WidgetTree->RootWidget != nullptr)
			{
				OutErrors.Add(FString::Printf(
					TEXT("Widget '%s' cannot be root: a root widget already exists ('%s'). Only the first top-level widget in the spec can be the root."),
					*WidgetName, *WidgetBP->WidgetTree->RootWidget->GetName()));
				WidgetBP->WidgetTree->RemoveWidget(NewWidget);
				continue;
			}
			WidgetBP->WidgetTree->RootWidget = NewWidget;
		}
		OutCreatedNames.Add(WidgetName);

		// Apply brush properties to Image widgets
		const TSharedPtr<FJsonObject>* BrushDef = nullptr;
		if (UImage* ImageWidget = Cast<UImage>(NewWidget))
		{
			if (Def->TryGetObjectField(TEXT("brush"), BrushDef) && BrushDef && BrushDef->IsValid())
			{
				// Apply asset (must come before GetBrush() snapshot so resource is captured)
				FString AssetPath;
				if ((*BrushDef)->TryGetStringField(TEXT("asset_path"), AssetPath))
				{
					if (UObject* Asset = LoadObject<UObject>(nullptr, *AssetPath))
					{
						if (UMaterialInterface* Mat = Cast<UMaterialInterface>(Asset)) ImageWidget->SetBrushFromMaterial(Mat);
						else if (UTexture2D* Tex = Cast<UTexture2D>(Asset)) ImageWidget->SetBrushFromTexture(Tex);
						else ImageWidget->SetBrushResourceObject(Asset);
					}
				}

				// Snapshot AFTER asset so resource is preserved when we call SetBrush()
				FSlateBrush ModifiedBrush = ImageWidget->GetBrush();
				bool bBrushModified = false;

				const TSharedPtr<FJsonObject>* TintObj = nullptr;
				if ((*BrushDef)->TryGetObjectField(TEXT("tint"), TintObj) && TintObj && TintObj->IsValid())
				{
					double R=1,G=1,B=1,A=1;
					(*TintObj)->TryGetNumberField(TEXT("r"),R); (*TintObj)->TryGetNumberField(TEXT("g"),G);
					(*TintObj)->TryGetNumberField(TEXT("b"),B); (*TintObj)->TryGetNumberField(TEXT("a"),A);
					ModifiedBrush.TintColor = FSlateColor(FLinearColor(R,G,B,A));
					bBrushModified = true;
				}

				FString DrawAsStr;
				TEnumAsByte<ESlateBrushDrawType::Type> DrawAsVal;
				if ((*BrushDef)->TryGetStringField(TEXT("draw_as"), DrawAsStr) && ParseDrawType(DrawAsStr, DrawAsVal))
				{
					ModifiedBrush.DrawAs = DrawAsVal;
					bBrushModified = true;
				}

				if (bBrushModified)
				{
					ImageWidget->SetBrush(ModifiedBrush);
				}
			}
		}

		// Apply post_buffer config to PostBufferUpdate widgets
		const TSharedPtr<FJsonObject>* PBDef = nullptr;
		if (UPostBufferUpdate* PBWidget = Cast<UPostBufferUpdate>(NewWidget))
		{
			if (Def->TryGetObjectField(TEXT("post_buffer"), PBDef) && PBDef && PBDef->IsValid())
			{
				// Delegate to the existing reflection-based approach used in set_post_buffer_update_config
				FProperty* Prop = UPostBufferUpdate::StaticClass()->FindPropertyByName(TEXT("UpdateBufferInfos"));
				FArrayProperty* ArrayProp = Prop ? CastField<FArrayProperty>(Prop) : nullptr;
				const TArray<TSharedPtr<FJsonValue>>* BuffersArr = nullptr;
				if (ArrayProp && (*PBDef)->TryGetArrayField(TEXT("buffers"), BuffersArr) && BuffersArr)
				{
					double BlurStrength = 0.0;
					bool bHasBlur = (*PBDef)->TryGetNumberField(TEXT("blur_strength"), BlurStrength) && BlurStrength > 0.0;
					static const ESlatePostRT BufferEnumValues[] = {
						ESlatePostRT::ESlatePostRT_0, ESlatePostRT::ESlatePostRT_1, ESlatePostRT::ESlatePostRT_2,
						ESlatePostRT::ESlatePostRT_3, ESlatePostRT::ESlatePostRT_4
					};
					TArray<FSlatePostBufferUpdateInfo> Infos;
					for (const TSharedPtr<FJsonValue>& BV : *BuffersArr)
					{
						if (!BV.IsValid()) continue;
						double Idx = 0; BV->TryGetNumber(Idx);
						int32 I = FMath::Clamp((int32)Idx, 0, 4);
						FSlatePostBufferUpdateInfo Info;
						Info.BufferToUpdate = BufferEnumValues[I];
						if (bHasBlur)
						{
							UPostBufferBlurUpdater* Blur = NewObject<UPostBufferBlurUpdater>(WidgetBP);
							Blur->GaussianBlurStrength = static_cast<float>(BlurStrength);
							Info.PostParamUpdater = Blur;
						}
						Infos.Add(Info);
					}
					PBWidget->Modify();
					TArray<FSlatePostBufferUpdateInfo>* TargetArray = ArrayProp->ContainerPtrToValuePtr<TArray<FSlatePostBufferUpdateInfo>>(PBWidget);
					*TargetArray = MoveTemp(Infos);
					FPropertyChangedEvent PChange(Prop, EPropertyChangeType::ValueSet);
					PBWidget->PostEditChangeProperty(PChange);
				}
			}
		}

		// Apply inline widget properties via the same logic as set_widget_property:
		// typed setter fast paths for Visibility, SizeBox, Spacer (these use UWidget API
		// methods that enable override flags, unlike raw reflection), then reflection fallback.
		const TSharedPtr<FJsonObject>* PropsDef = nullptr;
		if (Def->TryGetObjectField(TEXT("properties"), PropsDef) && PropsDef && PropsDef->IsValid())
		{
			for (const auto& Pair : (*PropsDef)->Values)
			{
				const FString PropName(Pair.Key);
				const TSharedPtr<FJsonValue>& PropValue = Pair.Value;

				if (!TrySetWidgetPropertyFromJson(NewWidget, PropName, PropValue))
				{
					OutErrors.Add(FString::Printf(TEXT("Widget '%s': property '%s' could not be set"), *WidgetName, *PropName));
				}
			}
		}

		// Recurse into children
		const TArray<TSharedPtr<FJsonValue>>* ChildDefs = nullptr;
		if (Def->TryGetArrayField(TEXT("children"), ChildDefs) && ChildDefs)
		{
			CreateWidgetsFromSpec(WidgetBP, ChildDefs, WidgetName, OutCreatedNames, OutErrors);
		}
	}
}

//------------------------------------------------------------------------------
// CreateWidgetFromSpec
//------------------------------------------------------------------------------

FECACommandResult FECACommand_CreateWidgetFromSpec::Execute(const TSharedPtr<FJsonObject>& Params)
{
	FString WidgetPath;
	if (!GetStringParam(Params, TEXT("widget_path"), WidgetPath))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: widget_path"));
	}

	FString ParentClassName = TEXT("UserWidget");
	GetStringParam(Params, TEXT("parent_class"), ParentClassName, false);

	// Resolve parent class
	UClass* ParentClass = FindObject<UClass>(nullptr, *FString::Printf(TEXT("/Script/UMG.%s"), *ParentClassName));
	if (!ParentClass) ParentClass = FindObject<UClass>(nullptr, *ParentClassName);
	if (!ParentClass) ParentClass = LoadClass<UUserWidget>(nullptr, *FString::Printf(TEXT("/Script/UMG.%s"), *ParentClassName));
	if (!ParentClass) ParentClass = UUserWidget::StaticClass();

	// Split path into package path and asset name. Both components are required.
	int32 SlashIdx;
	if (!WidgetPath.FindLastChar('/', SlashIdx) || SlashIdx == WidgetPath.Len() - 1)
	{
		return FECACommandResult::Error(TEXT("widget_path must be a full asset path with at least one '/' (e.g. /Game/UI/WBP_MyWidget)"));
	}
	// Strip fully-qualified object path suffix if present (e.g. /Game/UI/WBP_Foo.WBP_Foo → /Game/UI/WBP_Foo)
	FString PackagePath = WidgetPath;
	int32 DotIdx;
	if (PackagePath.FindChar(TEXT('.'), DotIdx))
	{
		PackagePath = PackagePath.Left(DotIdx);
	}
	const int32 PackageSlashIdx = PackagePath.Find(TEXT("/"), ESearchCase::IgnoreCase, ESearchDir::FromEnd);
	const FString AssetName = PackagePath.Mid(PackageSlashIdx + 1);

	// Check if the asset already exists — prevents assert crash in CreateBlueprint
	UObject* ExistingAsset = StaticFindObject(UWidgetBlueprint::StaticClass(), nullptr, *(PackagePath + TEXT(".") + AssetName));
	if (!ExistingAsset)
	{
		ExistingAsset = LoadObject<UWidgetBlueprint>(nullptr, *(PackagePath + TEXT(".") + AssetName));
	}
	if (ExistingAsset)
	{
		return FECACommandResult::Error(FString::Printf(
			TEXT("Asset already exists at: %s. Delete it first or use a different path."), *PackagePath));
	}

	// In UE, CreatePackage takes the FULL asset path (package name == asset path, e.g. /Game/UI/WBP_Foo).
	UPackage* Package = CreatePackage(*PackagePath);
	if (!Package)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Failed to create package: %s"), *WidgetPath));
	}

	UWidgetBlueprint* WidgetBP = Cast<UWidgetBlueprint>(FKismetEditorUtilities::CreateBlueprint(
		ParentClass, Package, FName(*AssetName),
		BPTYPE_Normal, UWidgetBlueprint::StaticClass(),
		UWidgetBlueprintGeneratedClass::StaticClass()
	));
	if (!WidgetBP)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Failed to create Widget Blueprint at: %s"), *WidgetPath));
	}

	TArray<FString> CreatedWidgets;
	TArray<FString> Errors;

	// Build widget hierarchy
	const TArray<TSharedPtr<FJsonValue>>* WidgetDefs = nullptr;
	if (Params->TryGetArrayField(TEXT("widgets"), WidgetDefs) && WidgetDefs)
	{
		CreateWidgetsFromSpec(WidgetBP, WidgetDefs, TEXT(""), CreatedWidgets, Errors);
	}

	// Add ViewModels
	const TArray<TSharedPtr<FJsonValue>>* VMDefs = nullptr;
	if (Params->TryGetArrayField(TEXT("viewmodels"), VMDefs) && VMDefs)
	{
		UMVVMEditorSubsystem* MVVMSubsystem = GEditor ? GEditor->GetEditorSubsystem<UMVVMEditorSubsystem>() : nullptr;
		if (MVVMSubsystem)
		{
			for (const TSharedPtr<FJsonValue>& VMVal : *VMDefs)
			{
				if (!VMVal.IsValid() || VMVal->Type != EJson::Object) continue;
				const TSharedPtr<FJsonObject>& VMDef = VMVal->AsObject();
				FString VMName, VMClass;
				VMDef->TryGetStringField(TEXT("name"),  VMName);
				VMDef->TryGetStringField(TEXT("class"), VMClass);
				if (VMClass.IsEmpty()) continue; // name is optional — defaults to class short name

				// Search for ViewModel class — use TObjectIterator fallback for plugin classes
				UClass* Class = FindObject<UClass>(nullptr, *VMClass);
				if (!Class) Class = FindObject<UClass>(nullptr, *FString::Printf(TEXT("/Script/ModelViewViewModel.%s"), *VMClass));
				if (!Class)
				{
					for (TObjectIterator<UClass> It; It; ++It)
					{
						if (It->GetName() == VMClass || It->GetAuthoredName() == VMClass)
						{
							Class = *It;
							break;
						}
					}
				}
				if (!Class) { Errors.Add(FString::Printf(TEXT("ViewModel class not found: %s"), *VMClass)); continue; }

				// FN_Main API registers the context under the class short name.
				// VMName is informational only in this API version — bindings should use the class short name.
				MVVMSubsystem->AddViewModel(WidgetBP, Class);
			}
		}
	}

	// Initial compile to ensure GeneratedClass exists before we access the CDO.
	// design_size_mode must be set on the CDO before the main compile so it serializes correctly.
	EnsureAllWidgetGuids(WidgetBP);
	FKismetEditorUtilities::CompileBlueprint(WidgetBP);

	// Set DesignSizeMode on the CDO — GeneratedClass is now guaranteed non-null after the compile above.
	{
		FString DesignModeName;
		if (GetStringParam(Params, TEXT("design_size_mode"), DesignModeName, false))
		{
			UUserWidget* CDO = WidgetBP->GeneratedClass ? Cast<UUserWidget>(WidgetBP->GeneratedClass->GetDefaultObject(true)) : nullptr;
			if (!CDO)
			{
				Errors.Add(TEXT("design_size_mode: CDO unavailable after initial compile — skipped"));
			}
			else
			{
				CDO->Modify();
				if (DesignModeName.Equals(TEXT("FillScreen"), ESearchCase::IgnoreCase))
					CDO->DesignSizeMode = EDesignPreviewSizeMode::FillScreen;
				else if (DesignModeName.Equals(TEXT("Desired"), ESearchCase::IgnoreCase))
					CDO->DesignSizeMode = EDesignPreviewSizeMode::Desired;
				else
					CDO->DesignSizeMode = EDesignPreviewSizeMode::Custom;
			}
		}
	}

	// Re-compile after CDO changes so MVVM GeneratedClass is fully up to date for self-bindings.
	FKismetEditorUtilities::CompileBlueprint(WidgetBP);

	// Add MVVM bindings
	const TArray<TSharedPtr<FJsonValue>>* BindingDefs = nullptr;
	if (Params->TryGetArrayField(TEXT("bindings"), BindingDefs) && BindingDefs)
	{
		UMVVMEditorSubsystem* MVVMSubsystem = GEditor ? GEditor->GetEditorSubsystem<UMVVMEditorSubsystem>() : nullptr;
		UMVVMBlueprintView* View = MVVMSubsystem ? MVVMSubsystem->GetView(WidgetBP) : nullptr;
		if (MVVMSubsystem && View)
		{
			for (const TSharedPtr<FJsonValue>& BindVal : *BindingDefs)
			{
				if (!BindVal.IsValid() || BindVal->Type != EJson::Object) continue;
				const TSharedPtr<FJsonObject>& BD = BindVal->AsObject();
				FString WidgetName, DestProp, VMName, VMProp;
				BD->TryGetStringField(TEXT("widget_name"), WidgetName);
				BD->TryGetStringField(TEXT("property"),    DestProp);
				BD->TryGetStringField(TEXT("vm_name"),     VMName);
				BD->TryGetStringField(TEXT("vm_property"), VMProp);
				if (DestProp.IsEmpty() || VMProp.IsEmpty()) continue;

				// Resolve ViewModel context
				const FMVVMBlueprintViewModelContext* VMContext = nullptr;
				if (!VMName.IsEmpty())
				{
					VMContext = View->FindViewModel(FName(*VMName));
					// FN_Main API registers VMs by class short name. Fall back to class-name lookup
					// so specs where VMName matches the class short name (the common case) always work.
					if (!VMContext)
					{
						for (const FMVVMBlueprintViewModelContext& Ctx : View->GetViewModels())
						{
							if (const UClass* C = Ctx.GetViewModelClass())
							{
								if (C->GetName().Equals(VMName, ESearchCase::IgnoreCase))
								{ VMContext = &Ctx; break; }
							}
						}
					}
					if (!VMContext)
					{
						Errors.Add(FString::Printf(TEXT("Binding: ViewModel '%s' not found — skipping"), *VMName));
						continue;
					}
				}
				else if (View->GetViewModels().Num() > 0)
				{
					// vm_name omitted — use first registered ViewModel
					VMContext = &View->GetViewModels()[0];
				}
				if (!VMContext) { Errors.Add(TEXT("Binding: no ViewModels registered on widget")); continue; }

				const UClass* VMClass = VMContext->GetViewModelClass();
				if (!VMClass) continue;

				FProperty* VMPropPtr = VMClass ? FindFProperty<FProperty>(VMClass, *VMProp) : nullptr;
				if (!VMPropPtr) { Errors.Add(FString::Printf(TEXT("Binding: property '%s' not found on ViewModel '%s' — skipping"), *VMProp, *VMName)); continue; }

				FMVVMBlueprintViewBinding& NewBinding = MVVMSubsystem->AddBinding(WidgetBP);
				MVVMSubsystem->SetBindingTypeForBinding(WidgetBP, NewBinding, EMVVMBindingMode::OneWayToDestination);

				FMVVMBlueprintPropertyPath SrcPath;
				SrcPath.SetViewModelId(VMContext->GetViewModelId());
				SrcPath.SetPropertyPath(WidgetBP, UE::MVVM::FMVVMConstFieldVariant(VMPropPtr));
				MVVMSubsystem->SetSourcePathForBinding(WidgetBP, NewBinding, SrcPath);

				// Destination path — skip binding with error if destination cannot be resolved
				bool bSelf = WidgetName.IsEmpty() || WidgetName.Equals(TEXT("self"), ESearchCase::IgnoreCase);
				FMVVMBlueprintPropertyPath DestPath;
				bool bDestResolved = false;
				if (bSelf)
				{
					const UClass* DestClass = WidgetBP->GeneratedClass;
					if (FProperty* DestPropPtr = DestClass ? FindFProperty<FProperty>(DestClass, *DestProp) : nullptr)
					{
						DestPath.SetSelfContext();
						DestPath.SetPropertyPath(WidgetBP, UE::MVVM::FMVVMConstFieldVariant(DestPropPtr));
						bDestResolved = true;
					}
				}
				else
				{
					UWidget* DestWidget = WidgetBP->WidgetTree->FindWidget(FName(*WidgetName));
					if (DestWidget)
					{
						if (FProperty* DestPropPtr = FindFProperty<FProperty>(DestWidget->GetClass(), *DestProp))
						{
							DestPath.SetWidgetName(FName(*WidgetName));
							DestPath.SetPropertyPath(WidgetBP, UE::MVVM::FMVVMConstFieldVariant(DestPropPtr));
							bDestResolved = true;
						}
					}
				}
				if (!bDestResolved)
				{
					Errors.Add(FString::Printf(
						TEXT("Binding: destination '%s.%s' not found — skipping"), *WidgetName, *DestProp));
					MVVMSubsystem->RemoveBinding(WidgetBP, NewBinding);
					continue;
				}
				MVVMSubsystem->SetDestinationPathForBinding(WidgetBP, NewBinding, DestPath, false);
			}
		}
	}

	// Add Blueprint variables from spec (must be before final compile so they exist on the CDO)
	const TArray<TSharedPtr<FJsonValue>>* VarDefs = nullptr;
	if (Params->TryGetArrayField(TEXT("variables"), VarDefs) && VarDefs)
	{
		for (const TSharedPtr<FJsonValue>& VarVal : *VarDefs)
		{
			const TSharedPtr<FJsonObject>* VarObj = nullptr;
			if (!VarVal->TryGetObject(VarObj) || !VarObj) continue;

			FString VarName, VarType;
			(*VarObj)->TryGetStringField(TEXT("name"), VarName);
			(*VarObj)->TryGetStringField(TEXT("type"), VarType);
			if (VarName.IsEmpty() || VarType.IsEmpty()) continue;

			// Map type string to FEdGraphPinType
			FEdGraphPinType PinType;
			if (VarType.Equals(TEXT("bool"), ESearchCase::IgnoreCase))
				PinType.PinCategory = UEdGraphSchema_K2::PC_Boolean;
			else if (VarType.Equals(TEXT("int"), ESearchCase::IgnoreCase) || VarType.Equals(TEXT("int32"), ESearchCase::IgnoreCase))
				PinType.PinCategory = UEdGraphSchema_K2::PC_Int;
			else if (VarType.Equals(TEXT("float"), ESearchCase::IgnoreCase))
				PinType.PinCategory = UEdGraphSchema_K2::PC_Real;
			else if (VarType.Equals(TEXT("string"), ESearchCase::IgnoreCase))
				PinType.PinCategory = UEdGraphSchema_K2::PC_String;
			else if (VarType.Equals(TEXT("name"), ESearchCase::IgnoreCase))
				PinType.PinCategory = UEdGraphSchema_K2::PC_Name;
			else if (VarType.Equals(TEXT("text"), ESearchCase::IgnoreCase))
				PinType.PinCategory = UEdGraphSchema_K2::PC_Text;
			else if (VarType.Equals(TEXT("object"), ESearchCase::IgnoreCase))
				PinType.PinCategory = UEdGraphSchema_K2::PC_Object;
			else
				PinType.PinCategory = UEdGraphSchema_K2::PC_Object; // default fallback

			if (!FBlueprintEditorUtils::AddMemberVariable(WidgetBP, FName(*VarName), PinType))
			{
				Errors.Add(FString::Printf(TEXT("variables: failed to add '%s' (name collision or invalid type)"), *VarName));
			}
		}
	}

	// Add Blueprint functions from spec
	const TArray<TSharedPtr<FJsonValue>>* FuncDefs = nullptr;
	if (Params->TryGetArrayField(TEXT("functions"), FuncDefs) && FuncDefs)
	{
		for (const TSharedPtr<FJsonValue>& FuncVal : *FuncDefs)
		{
			const TSharedPtr<FJsonObject>* FuncObj = nullptr;
			if (!FuncVal->TryGetObject(FuncObj) || !FuncObj) continue;

			FString FuncName;
			(*FuncObj)->TryGetStringField(TEXT("name"), FuncName);
			if (FuncName.IsEmpty()) continue;

			// Create function graph
			UEdGraph* NewGraph = FBlueprintEditorUtils::CreateNewGraph(
				WidgetBP, FName(*FuncName), UEdGraph::StaticClass(), UEdGraphSchema_K2::StaticClass());
			if (NewGraph)
			{
				FBlueprintEditorUtils::AddFunctionGraph<UFunction>(WidgetBP, NewGraph, true, nullptr);

				// Add parameters
				const TArray<TSharedPtr<FJsonValue>>* ParamDefs = nullptr;
				if ((*FuncObj)->TryGetArrayField(TEXT("params"), ParamDefs) && ParamDefs)
				{
					UK2Node_FunctionEntry* EntryNode = nullptr;
					for (UEdGraphNode* Node : NewGraph->Nodes)
					{
						if (UK2Node_FunctionEntry* Found = Cast<UK2Node_FunctionEntry>(Node))
						{
							EntryNode = Found;
							break;
						}
					}

					if (EntryNode)
					{
						for (const TSharedPtr<FJsonValue>& ParamVal : *ParamDefs)
						{
							const TSharedPtr<FJsonObject>* ParamObj = nullptr;
							if (!ParamVal->TryGetObject(ParamObj) || !ParamObj) continue;

							FString ParamName, ParamType;
							(*ParamObj)->TryGetStringField(TEXT("name"), ParamName);
							(*ParamObj)->TryGetStringField(TEXT("type"), ParamType);
							if (ParamName.IsEmpty()) continue;

							FEdGraphPinType ParamPinType;
							if (ParamType.Equals(TEXT("bool"), ESearchCase::IgnoreCase))
								ParamPinType.PinCategory = UEdGraphSchema_K2::PC_Boolean;
							else if (ParamType.Equals(TEXT("int"), ESearchCase::IgnoreCase) || ParamType.Equals(TEXT("int32"), ESearchCase::IgnoreCase))
								ParamPinType.PinCategory = UEdGraphSchema_K2::PC_Int;
							else if (ParamType.Equals(TEXT("float"), ESearchCase::IgnoreCase))
								ParamPinType.PinCategory = UEdGraphSchema_K2::PC_Real;
							else if (ParamType.Equals(TEXT("string"), ESearchCase::IgnoreCase))
								ParamPinType.PinCategory = UEdGraphSchema_K2::PC_String;
							else if (ParamType.Equals(TEXT("name"), ESearchCase::IgnoreCase))
								ParamPinType.PinCategory = UEdGraphSchema_K2::PC_Name;
							else if (ParamType.Equals(TEXT("text"), ESearchCase::IgnoreCase))
								ParamPinType.PinCategory = UEdGraphSchema_K2::PC_Text;
							else
								ParamPinType.PinCategory = UEdGraphSchema_K2::PC_Object;

							if (!EntryNode->CreateUserDefinedPin(FName(*ParamName), ParamPinType, EGPD_Output))
							{
								Errors.Add(FString::Printf(TEXT("functions: failed to add param '%s' to '%s' (duplicate or invalid)"), *ParamName, *FuncName));
							}
						}
					}
				}
			}
		}
	}

	// Re-compile after MVVM bindings are set up, then save
	EnsureAllWidgetGuids(WidgetBP);
	FKismetEditorUtilities::CompileBlueprint(WidgetBP);

	// Set CDO properties AFTER final compile — BP variables (LaneCount, etc.) only exist
	// on the generated class CDO after the variables are added and the BP is fully compiled.
	const TSharedPtr<FJsonObject>* CdoPropsDef = nullptr;
	if (Params->TryGetObjectField(TEXT("cdo_properties"), CdoPropsDef) && CdoPropsDef && CdoPropsDef->IsValid())
	{
		UObject* CDO = WidgetBP->GeneratedClass ? WidgetBP->GeneratedClass->GetDefaultObject(true) : nullptr;
		if (CDO)
		{
			CDO->Modify();
			for (const auto& Pair : (*CdoPropsDef)->Values)
			{
				const FString PropName(Pair.Key);
				if (!TrySetPropertyFromJson(CDO, PropName, Pair.Value))
				{
					Errors.Add(FString::Printf(TEXT("cdo_properties: '%s' could not be set on CDO"), *PropName));
				}
			}
			// Re-compile so CDO changes are serialized
			FKismetEditorUtilities::CompileBlueprint(WidgetBP);
		}
		else
		{
			Errors.Add(TEXT("cdo_properties: CDO unavailable after compile"));
		}
	}

	UEditorLoadingAndSavingUtils::SavePackages({ WidgetBP->GetOutermost() }, false);

	// Result
	TSharedPtr<FJsonObject> Result = MakeResult();
	Result->SetStringField(TEXT("widget_path"), WidgetBP->GetPathName());
	Result->SetNumberField(TEXT("widgets_created"), CreatedWidgets.Num());
	Result->SetBoolField  (TEXT("has_errors"), !Errors.IsEmpty());

	if (!Errors.IsEmpty())
	{
		TArray<TSharedPtr<FJsonValue>> ErrArr;
		for (const FString& E : Errors) ErrArr.Add(MakeShared<FJsonValueString>(E));
		Result->SetArrayField(TEXT("errors"), ErrArr);
	}

	return FECACommandResult::Success(Result);
}

//------------------------------------------------------------------------------
// SetWidgetDesignSize
//------------------------------------------------------------------------------
FECACommandResult FECACommand_SetWidgetDesignSize::Execute(const TSharedPtr<FJsonObject>& Params)
{
	FString WidgetPath;
	if (!GetStringParam(Params, TEXT("widget_path"), WidgetPath))
		return FECACommandResult::Error(TEXT("Missing required parameter: widget_path"));

	UWidgetBlueprint* WidgetBP = LoadWidgetBlueprintFromPath(WidgetPath);
	if (!WidgetBP)
		return FECACommandResult::Error(FString::Printf(TEXT("Widget Blueprint not found: %s"), *WidgetPath));

	// DesignTimeSize and DesignSizeMode live on the UUserWidget CDO.
	// We must Modify() the CDO (marks it for serialization) before changing its properties.
	UUserWidget* CDO = nullptr;
	if (WidgetBP->GeneratedClass)
		CDO = Cast<UUserWidget>(WidgetBP->GeneratedClass->GetDefaultObject(true));

	if (!CDO)
		return FECACommandResult::Error(TEXT("Failed to get CDO for widget blueprint"));

	// Apply size if provided
	double SizeX = -1, SizeY = -1;
	bool bHasSizeX = Params->TryGetNumberField(TEXT("size_x"), SizeX);
	bool bHasSizeY = Params->TryGetNumberField(TEXT("size_y"), SizeY);

	// Apply mode if provided
	FString ModeStr;
	GetStringParam(Params, TEXT("mode"), ModeStr, false);
	EDesignPreviewSizeMode NewMode = CDO->DesignSizeMode;
	if (!ModeStr.IsEmpty())
	{
		if (ModeStr.Equals(TEXT("Custom"), ESearchCase::IgnoreCase))
			NewMode = EDesignPreviewSizeMode::Custom;
		else if (ModeStr.Equals(TEXT("FillScreen"), ESearchCase::IgnoreCase))
			NewMode = EDesignPreviewSizeMode::FillScreen;
		else if (ModeStr.Equals(TEXT("Desired"), ESearchCase::IgnoreCase))
			NewMode = EDesignPreviewSizeMode::Desired;
		else
			return FECACommandResult::Error(FString::Printf(
				TEXT("Invalid mode '%s'. Valid: Custom, FillScreen, Desired"), *ModeStr));
	}

	// Only modify/save if something actually changed
	if (bHasSizeX || bHasSizeY || !ModeStr.IsEmpty())
	{
		// Modify() BEFORE mutations so the transaction system snapshots pre-change state.
		CDO->Modify();
		WidgetBP->Modify();

		if (bHasSizeX) CDO->DesignTimeSize.X = static_cast<float>(SizeX);
		if (bHasSizeY) CDO->DesignTimeSize.Y = static_cast<float>(SizeY);
		if (!ModeStr.IsEmpty()) CDO->DesignSizeMode = NewMode;

		// Compile so the CDO change is serialized into the package.
		FKismetEditorUtilities::CompileBlueprint(WidgetBP);
		UEditorLoadingAndSavingUtils::SavePackages({ WidgetBP->GetOutermost() }, false);
	}

	// Return current values (whether changed or just read)
	FString CurrentMode;
	switch (static_cast<uint8>(CDO->DesignSizeMode))
	{
		case static_cast<uint8>(EDesignPreviewSizeMode::Custom):     CurrentMode = TEXT("Custom");     break;
		case static_cast<uint8>(EDesignPreviewSizeMode::FillScreen): CurrentMode = TEXT("FillScreen"); break;
		case static_cast<uint8>(EDesignPreviewSizeMode::Desired):    CurrentMode = TEXT("Desired");    break;
		default:                                                      CurrentMode = TEXT("Unknown");    break;
	}

	TSharedPtr<FJsonObject> Result = MakeResult();
	Result->SetNumberField(TEXT("size_x"), CDO->DesignTimeSize.X);
	Result->SetNumberField(TEXT("size_y"), CDO->DesignTimeSize.Y);
	Result->SetStringField(TEXT("mode"), CurrentMode);
	return FECACommandResult::Success(Result);
}


