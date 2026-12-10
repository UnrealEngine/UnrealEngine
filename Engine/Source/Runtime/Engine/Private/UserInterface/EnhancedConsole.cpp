// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Engine/EnhancedConsole.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Containers/StringView.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LevelScriptActor.h"
#include "Engine/LocalPlayer.h"
#include "Engine/Texture2D.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/InputSettings.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Misc/DefaultValueHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/TextFilter.h"
#include "Modules/ModuleManager.h"
#include "Stats/StatsData.h"
#include "TextureResource.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectIterator.h"
#include "Widgets/SViewport.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EnhancedConsole)

namespace EnhancedConsolePrivate
{
static const uint32 MAX_AUTOCOMPLETION_LINES = 20;
static const FName NAME_Typing = FName("Typing");
static const FName NAME_Open = FName("Open");

namespace ConsoleDefs
{
	/** Colors */
	static const FColor BorderColor(140, 140, 140);
	static const FColor CursorColor(255, 255, 255);
	static const FColor AutocompleteBackgroundColor(0, 0, 0);
	static const FColor CursorLineColor(0, 50, 0);
	static const int32 AutocompleteGap = 6;

	/** Text that appears before the user's typed input string that acts as a visual cue for the editable area */
	static const FString LeadingInputText(" > ");
}

typedef TTextFilter< const FAutoCompleteCommand& > FCheatTextFilter;

static void CommandToStringArray(const FAutoCompleteCommand& Command, OUT TArray< FString >& StringArray)
{
	StringArray.Add(Command.Command);
}

static bool IsLegacyConsoleSearch()
{
	static IConsoleVariable* LegacySearch = IConsoleManager::Get().FindConsoleVariable(TEXT("console.searchmode.legacy"));
	return LegacySearch != nullptr && LegacySearch->GetBool();
}

class FConsoleVariableAutoCompleteVisitor
{
public:
	// @param Name must not be 0
	// @param CVar must not be 0
#if !UE_BUILD_SHIPPING
	static void OnConsoleVariable(const TCHAR* Name, IConsoleObject* CVar, TArray<struct FAutoCompleteCommand>* Sink, bool bUseCommandTemplates)
#else
	static void OnConsoleVariable(const TCHAR* Name, IConsoleObject* CVar, TArray<struct FAutoCompleteCommand>* Sink)
#endif
	{
		if (!CVar->IsEnabled())
		{
			return;
		}

		const UConsoleSettings* ConsoleSettings = GetDefault<UConsoleSettings>();

		// can be optimized
		// Append directly to keep console discovery linear as the registered command count grows.
		const int32 NewIdx = Sink->AddDefaulted();
		FAutoCompleteCommand& Cmd = (*Sink)[NewIdx];
		Cmd.Command = Name;

		if (ConsoleSettings->bDisplayHelpInAutoComplete)
		{
			TArray<FString> Lines;
			FString(CVar->GetHelp()).ParseIntoArrayLines(Lines, true);
			if (Lines.Num())
			{
				Cmd.Desc = Lines[0];
			}
		}

		IConsoleVariable* CVariable = CVar->AsVariable();
		if (CVariable)
		{
#if !UE_BUILD_SHIPPING
			if (bUseCommandTemplates)
			{
				Cmd.bIsConsoleVariable = true;
				Cmd.SearchCommand = Name;
			}
#endif

			if (CVar->TestFlags(ECVF_ReadOnly))
			{
				Cmd.Color = ConsoleSettings->AutoCompleteFadedColor;
			}
			else
			{
				Cmd.Color = ConsoleSettings->AutoCompleteCVarColor;
			}
		}
		else
		{
			Cmd.Color = ConsoleSettings->AutoCompleteCommandColor;
		}
	}
};
}

UEnhancedConsole::UEnhancedConsole(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

namespace UE::ConsoleCompletion
{
	static bool StartsWithCommand(FStringView Input, FStringView Command)
	{
		return Input.StartsWith(Command, ESearchCase::IgnoreCase) && (Input.Len() == Command.Len() || FChar::IsWhitespace(Input[Command.Len()]));
	}

	static bool FindParameter(const FString& Input, int32 SearchStart, int32& OutStart, int32& OutEnd)
	{
		for (int32 Index = SearchStart; Index < Input.Len(); ++Index)
		{
			if (Input[Index] != TEXT('<'))
			{
				continue;
			}

			int32 Depth = 1;
			bool bHasType = false;
			for (int32 End = Index + 1; End < Input.Len(); ++End)
			{
				bHasType |= Input[End] == TEXT(':');
				Depth += Input[End] == TEXT('<') ? 1 : 0;
				Depth -= Input[End] == TEXT('>') ? 1 : 0;
				if (Depth == 0)
				{
					if (bHasType)
					{
						OutStart = Index;
						OutEnd = End + 1;
						return true;
					}

					break;
				}
			}
		}

		return false;
	}

	static FString FitText(UCanvas* Canvas, UFont* Font, const FString& Text, float AvailableWidth, bool bDPIAware, float Scale)
	{
		if (Canvas == nullptr || Font == nullptr || AvailableWidth <= 0.0f)
		{
			return FString();
		}

		float Width = 0.0f;
		float Height = 0.0f;
		Canvas->StrLen(Font, Text, Width, Height, bDPIAware);
		Width *= Scale;
		if (Width <= AvailableWidth)
		{
			return Text;
		}

		const FString Ellipsis = TEXT("...");
		Canvas->StrLen(Font, Ellipsis, Width, Height, bDPIAware);
		Width *= Scale;
		if (Width > AvailableWidth)
		{
			return FString();
		}

		int32 Lower = 0;
		int32 Upper = Text.Len();
		while (Lower < Upper)
		{
			const int32 Middle = Lower + (Upper - Lower + 1) / 2;
			Canvas->StrLen(Font, Text.Left(Middle) + Ellipsis, Width, Height, bDPIAware);
			Width *= Scale;
			if (Width <= AvailableWidth)
			{
				Lower = Middle;
			}
			else
			{
				Upper = Middle - 1;
			}
		}

		return Text.Left(Lower) + Ellipsis;
	}

	static void DrawTarget(UCanvas* Canvas, UFont* Font, FVector2D Position, FVector2D Size, bool bServer, float Scale)
	{
		const FLinearColor Background(bServer ? FColor(25, 75, 128) : FColor(20, 83, 56));
		FCanvasTileItem Tile(Position, Size, Background);
		Canvas->DrawItem(Tile);
		FCanvasTextItem Text(Position + FVector2D(EnhancedConsolePrivate::ConsoleDefs::AutocompleteGap / 2.0f, 0.0f), FText::FromString(bServer ? TEXT("Server") : TEXT("Client")), Font, FLinearColor::White);
		Text.Scale = FVector2D(Scale, Scale);
		Canvas->DrawItem(Text);
	}

	static bool ValueChanged(const FAutoCompleteCommand& Command, const FString& Value, const FString& DefaultValue)
	{
#if !UE_BUILD_SHIPPING
		if (!Command.ParameterHints.IsEmpty())
		{
			if (Command.ParameterHints[0].EndsWith(TEXT(":Bool>")))
			{
				return (Value == TEXT("1") || Value.Equals(TEXT("true"), ESearchCase::IgnoreCase)) != (DefaultValue == TEXT("1") || DefaultValue.Equals(TEXT("true"), ESearchCase::IgnoreCase));
			}

			if (Command.ParameterHints[0].EndsWith(TEXT(":Int>")) || Command.ParameterHints[0].EndsWith(TEXT(":Float>")))
			{
				return FCString::Atod(*Value) != FCString::Atod(*DefaultValue);
			}
		}
#endif

		return !Value.Equals(DefaultValue, ESearchCase::CaseSensitive);
	}
}

bool UEnhancedConsole::IsEnhancedConsoleEnabled() const
{
	return true;
}

void UEnhancedConsole::ResetConsole()
{
	InputExecutionPrefix.Reset();
	CommandInputError.Reset();
	AutoCompleteParameterSelectionStart = INDEX_NONE;
	AutoCompleteParameterSelectionEnd = INDEX_NONE;
	GeneratedAutoCompleteParameterHints.Reset();
	bSuppressAutoCompletePreview = false;
	AutoComplete.Reset();
	PrecompletedInputLine.Reset();
	LastAutoCompletedCommand.Reset();
	bAutoCompleteLocked = false;
	bIsRuntimeAutoCompleteUpToDate = false;
}

void UEnhancedConsole::OnEnhancedConsoleChanged()
{
	// Switching off must restore the old input path without leaving new completion state behind.
	if (!IsEnhancedConsoleEnabled() && !InputExecutionPrefix.IsEmpty() && !TypedStr.IsEmpty() && !TypedStr.StartsWith(InputExecutionPrefix))
	{
		TypedStr = InputExecutionPrefix + TypedStr;
	}

	ResetConsole();
}

FString UEnhancedConsole::GetAutoCompleteSearchText(const FString& Input) const
{
	return Input;
}

FString UEnhancedConsole::BuildAutoCompleteInput(const FAutoCompleteCommand& Command, const FString& Input) const
{
	return Command.Command;
}

bool UEnhancedConsole::PrepareConsoleCommand(FString& Command, FString& Error)
{
	Error.Reset();
	return true;
}

void UEnhancedConsole::RefreshConsoleVariableValues()
{
}

void UEnhancedConsole::AugmentAutoCompleteHistory(TArray<FAutoCompleteCommand>& List)
{
}

bool UEnhancedConsole::GetCachedConsoleVariableValue(const FString& Command, FString& Value, FString& DefaultValue, bool& bAvailable) const
{
	return false;
}

FConsoleStyleOverrides UEnhancedConsole::GetConsoleStyleOverrides() const
{
	FConsoleStyleOverrides Style;
	Style.PlaceholderColor = ConsoleSettings->AutoCompleteFadedColor;
	return Style;
}

bool UEnhancedConsole::SelectAutoCompleteParameter(bool bReverse)
{
	int32 Start = INDEX_NONE;
	int32 End = INDEX_NONE;
	int32 Search = 0;
	int32 PreviousStart = INDEX_NONE;
	int32 PreviousEnd = INDEX_NONE;
	while (UE::ConsoleCompletion::FindParameter(TypedStr, Search, Start, End))
	{
		if (!bReverse && Start >= TypedStrPos && Start != AutoCompleteParameterSelectionStart)
		{
			AutoCompleteParameterSelectionStart = Start;
			AutoCompleteParameterSelectionEnd = End;
			SetCursorPos(Start);
			return true;
		}

		if (Start < TypedStrPos)
		{
			PreviousStart = Start;
			PreviousEnd = End;
		}

		Search = End;
	}

	if (bReverse && PreviousStart != INDEX_NONE)
	{
		Start = PreviousStart;
		End = PreviousEnd;
	}
	else if (!UE::ConsoleCompletion::FindParameter(TypedStr, 0, Start, End))
	{
		return false;
	}

	AutoCompleteParameterSelectionStart = Start;
	AutoCompleteParameterSelectionEnd = End;
	SetCursorPos(Start);
	return true;
}

bool UEnhancedConsole::RemoveSelectedAutoCompleteParameter()
{
	if (AutoCompleteParameterSelectionStart == INDEX_NONE || AutoCompleteParameterSelectionEnd > TypedStr.Len())
	{
		return false;
	}

	const int32 Start = AutoCompleteParameterSelectionStart;
	FString Input = TypedStr;
	Input.RemoveAt(Start, AutoCompleteParameterSelectionEnd - Start, EAllowShrinking::No);
	SetInputText(Input);
	SetCursorPos(Start);
	return true;
}

bool UEnhancedConsole::RemoveGeneratedAutoCompleteParameters(bool& bCursorWasInParameter)
{
	bCursorWasInParameter = AutoCompleteParameterSelectionStart != INDEX_NONE;
	FString Input = TypedStr;
	int32 Cursor = TypedStrPos;
	bool bRemoved = false;
	for (const FString& Hint : GeneratedAutoCompleteParameterHints)
	{
		if (Hint.IsEmpty())
		{
			continue;
		}

		int32 Index = Input.Find(Hint, ESearchCase::CaseSensitive);
		while (Index != INDEX_NONE)
		{
			const int32 End = Index + Hint.Len();
			bCursorWasInParameter |= Cursor >= Index && Cursor <= End;
			const int32 Start = Index > 0 && FChar::IsWhitespace(Input[Index - 1]) ? Index - 1 : Index;
			Cursor -= FMath::Clamp(Cursor - Start, 0, End - Start);
			Input.RemoveAt(Start, End - Start, EAllowShrinking::No);
			bRemoved = true;
			Index = Input.Find(Hint, ESearchCase::CaseSensitive);
		}
	}

	GeneratedAutoCompleteParameterHints.Reset();
	if (bRemoved)
	{
		SetInputText(Input);
		SetCursorPos(Cursor);
	}

	return bRemoved;
}

bool UEnhancedConsole::CycleConsoleTarget()
{
#if UE_BUILD_SHIPPING
	return false;
#else
	if (ConsoleState == NAME_None || !IsEnhancedConsoleEnabled())
	{
		return false;
	}

	const int32 CurrentIndex = AutoCompleteIndex + FMath::Max(0, AutoCompleteCursor);
	if (!AutoComplete.IsValidIndex(CurrentIndex))
	{
		return false;
	}

	const FString CurrentCommandName = AutoComplete[CurrentIndex].SearchCommand;
	const FStringView CurrentExecutionPrefix = AutoComplete[CurrentIndex].GetExecutionPrefix();
	for (int32 Index = 0; Index < AutoComplete.Num(); ++Index)
	{
		if (AutoComplete[Index].SearchCommand.IsEmpty() || !AutoComplete[Index].SearchCommand.Equals(CurrentCommandName, ESearchCase::IgnoreCase) || AutoComplete[Index].GetExecutionPrefix().Equals(CurrentExecutionPrefix, ESearchCase::IgnoreCase))
		{
			continue;
		}

		const bool bIsConsoleVariable = AutoComplete[Index].bIsConsoleVariable;
		const FString CandidateCommand = AutoComplete[Index].Command;
		const FString Prefix(AutoComplete[Index].GetExecutionPrefix());
		FString Value;
		FString DefaultValue;
		bool bAvailable = true;
		if (bIsConsoleVariable && GetCachedConsoleVariableValue(CandidateCommand, Value, DefaultValue, bAvailable) && !bAvailable)
		{
			continue;
		}

		FString Input = TypedStr;
		const int32 OldCursor = TypedStrPos;
		const int32 OldSelectionStart = AutoCompleteParameterSelectionStart;
		const int32 OldSelectionEnd = AutoCompleteParameterSelectionEnd;
		if (InputExecutionPrefix.IsEmpty())
		{
			Input.RemoveFromStart(Prefix);
		}
		else
		{
			Input.RemoveFromStart(InputExecutionPrefix);
		}

		const int32 Removed = TypedStr.Len() - Input.Len();
		SetInputText(Input);
		InputExecutionPrefix = Prefix;
		SetCursorPos(FMath::Clamp(OldCursor - Removed, 0, TypedStr.Len()));
		if (OldSelectionStart >= Removed && OldSelectionEnd >= OldSelectionStart)
		{
			AutoCompleteParameterSelectionStart = OldSelectionStart - Removed;
			AutoCompleteParameterSelectionEnd = OldSelectionEnd - Removed;
		}

		if (Index < AutoCompleteIndex || Index >= AutoCompleteIndex + static_cast<int32>(EnhancedConsolePrivate::MAX_AUTOCOMPLETION_LINES))
		{
			AutoCompleteIndex = FMath::Max(0, Index - static_cast<int32>(EnhancedConsolePrivate::MAX_AUTOCOMPLETION_LINES) + 1);
		}

		AutoCompleteCursor = Index - AutoCompleteIndex;
		UpdatePrecompletedInputLine();
		return true;
	}

	return false;
#endif
}
void UEnhancedConsole::BuildRuntimeAutoCompleteList(bool bForce)
{
	LLM_SCOPE(ELLMTag::EngineMisc);

#if ALLOW_CONSOLE
	if (!bForce)
	{
		// unless forced delay updating until needed
		bIsRuntimeAutoCompleteUpToDate = false;
		return;
	}

	// clear the existing tree
	//@todo - probably only need to rebuild the tree + partial command list on level load
	for (int32 Idx = 0; Idx < AutoCompleteTree.ChildNodes.Num(); Idx++)
	{
		FAutoCompleteNode* Node = AutoCompleteTree.ChildNodes[Idx];
		delete Node;
	}

	AutoCompleteTree.ChildNodes.Reset();

	// copy the manual list first
	AutoCompleteList.Reset();
	AutoCompleteList.AddDefaulted(ConsoleSettings->ManualAutoCompleteList.Num());
	for (int32 Idx = 0; Idx < ConsoleSettings->ManualAutoCompleteList.Num(); Idx++)
	{
		AutoCompleteList[Idx] = ConsoleSettings->ManualAutoCompleteList[Idx];
		AutoCompleteList[Idx].Color = ConsoleSettings->AutoCompleteCommandColor;
	}

	// systems that have registered to want to introduce entries
	RegisterConsoleAutoCompleteEntries.Broadcast(AutoCompleteList);

	// console variables
	{
		IConsoleManager::Get().ForEachConsoleObjectThatStartsWith(
			FConsoleObjectVisitor::CreateStatic(
				&EnhancedConsolePrivate::FConsoleVariableAutoCompleteVisitor::OnConsoleVariable,
				&AutoCompleteList
#if !UE_BUILD_SHIPPING
				, IsEnhancedConsoleEnabled()
#endif
				));
	}

	// iterate through script exec functions and append to the list
	for (TObjectIterator<UFunction> It; It; ++It)
	{
		UFunction* Func = *It;

		// Determine whether or not this is a level script event that we can call (must be defined in the level script actor and not in parent, and has no return value)
		const UClass* FuncOuter = Cast<UClass>(Func->GetOuter());
		const bool bIsLevelScriptFunction = FuncOuter
			&& (FuncOuter->IsChildOf(ALevelScriptActor::StaticClass()))
			&& (FuncOuter != ALevelScriptActor::StaticClass())
			&& (Func->ReturnValueOffset == MAX_uint16)
			&& (Func->GetSuperFunction() == nullptr);

		// exec functions that either have no parent, level script events, or are in the global state (filtering some unnecessary dupes)
		if ((Func->HasAnyFunctionFlags(FUNC_Exec) && (Func->GetSuperFunction() == nullptr || FuncOuter))
			|| bIsLevelScriptFunction)
		{
			FString FuncName = Func->GetName();
			if (FDefaultValueHelper::HasWhitespaces(FuncName))
			{
				FuncName = FString::Printf(TEXT("\"%s\""), *FuncName);
			}
			if (bIsLevelScriptFunction)
			{
				FuncName = FString("ce ") + FuncName;
			}

			int32 Idx = 0;
			for (; Idx < AutoCompleteList.Num(); ++Idx)
			{
				if (AutoCompleteList[Idx].Command == FuncName)
				{
					break;
				}
			}

			const int32 NewIdx = (Idx < AutoCompleteList.Num()) ? Idx : AutoCompleteList.AddDefaulted();
			AutoCompleteList[NewIdx].Command = FuncName;
			AutoCompleteList[NewIdx].Color = ConsoleSettings->AutoCompleteCommandColor;
#if !UE_BUILD_SHIPPING
			if (IsEnhancedConsoleEnabled() && Func->HasAnyFunctionFlags(FUNC_Exec))
			{
				AutoCompleteList[NewIdx].ExecFunction = Func;
				AutoCompleteList[NewIdx].SearchCommand = FuncName;
			}
#endif

			bool bFoundAProperty = false;
			FString Desc;

			// build a help string
			// append each property (and it's type) to the help string
			for (TFieldIterator<FProperty> PropIt(Func); PropIt && (PropIt->PropertyFlags & CPF_Parm); ++PropIt)
			{
				if (!bFoundAProperty)
				{
					Desc += TEXT("(");
					bFoundAProperty = true;
				}
				else
				{
					Desc += TEXT(" ");
				}

				FProperty* Prop = *PropIt;
				Desc += FString::Printf(TEXT("%s[%s]"), *Prop->GetName(), *Prop->GetCPPType());
			}

			if (bFoundAProperty)
			{
				Desc += TEXT(") ");
			}

#if !UE_BUILD_SHIPPING
			if (IsEnhancedConsoleEnabled())
			{
				Desc.Reset();
			}
#endif

#if WITH_EDITORONLY_DATA
			const FText Tooltip = Func->GetToolTipText();
#if !UE_BUILD_SHIPPING
			if (!Tooltip.IsEmpty() && (!IsEnhancedConsoleEnabled() || AutoCompleteList[NewIdx].Desc.IsEmpty()))
#else
			if (!Tooltip.IsEmpty())
#endif
			{
				Desc += Tooltip.ToString() + TEXT(" ");
			}
#endif // WITH_EDITORONLY_DATA

			AutoCompleteList[NewIdx].Desc = Desc + AutoCompleteList[NewIdx].Desc;
		}
	}

	// enumerate maps
	{
		auto FindPackagesInDirectory = [](TArray<FString>& OutPackages, const FString& InPath)
		{
			FString PackagePath;
			if (FPackageName::TryConvertFilenameToLongPackageName(InPath, PackagePath))
			{
				if (FAssetRegistryModule* AssetRegistryModule = FModuleManager::LoadModulePtr<FAssetRegistryModule>(TEXT("AssetRegistry")))
				{
					TArray<FAssetData> Assets;
					AssetRegistryModule->Get().GetAssetsByPath(FName(*PackagePath), Assets, true);

					for (const FAssetData& Asset : Assets)
					{
						if (!!(Asset.PackageFlags & PKG_ContainsMap) && Asset.IsUAsset())
						{
							OutPackages.AddUnique(Asset.AssetName.ToString());
						}
					}
				}
			}
			TArray<FString> Filenames;
			FPackageName::FindPackagesInDirectory(Filenames, InPath);

			for (const FString& Filename : Filenames)
			{
				const int32 NameStartIdx = Filename.Find(TEXT("/"), ESearchCase::IgnoreCase, ESearchDir::FromEnd);
				const int32 ExtIdx = Filename.Find(*FPackageName::GetMapPackageExtension(), ESearchCase::IgnoreCase, ESearchDir::FromEnd);

				if (NameStartIdx != INDEX_NONE && ExtIdx != INDEX_NONE)
				{
					OutPackages.AddUnique(Filename.Mid(NameStartIdx + 1, ExtIdx - NameStartIdx - 1));
				}
			}
		};

		TArray<FString> Packages;
		for (const FString& MapPath : ConsoleSettings->AutoCompleteMapPaths)
		{
			FindPackagesInDirectory(Packages, FString::Printf(TEXT("%s%s"), *FPaths::ProjectDir(), *MapPath));
		}

		FindPackagesInDirectory(Packages, FPaths::GameUserDeveloperDir());

		for (const FString& MapName : Packages)
		{
			int32 NewIdx = 0;
			// put _P maps at the front so that they match early, since those are generally the maps we want to actually open
			if (MapName.EndsWith(TEXT("_P")))
			{
				AutoCompleteList.InsertDefaulted(0, 3);
			}
			else
			{
				NewIdx = AutoCompleteList.AddDefaulted(3);
			}

			AutoCompleteList[NewIdx].Command = FString::Printf(TEXT("open %s"), *MapName);
			AutoCompleteList[NewIdx].Color = ConsoleSettings->AutoCompleteCommandColor;
			AutoCompleteList[NewIdx + 1].Command = FString::Printf(TEXT("travel %s"), *MapName);
			AutoCompleteList[NewIdx + 1].Color = ConsoleSettings->AutoCompleteCommandColor;
			AutoCompleteList[NewIdx + 2].Command = FString::Printf(TEXT("servertravel %s"), *MapName);
			AutoCompleteList[NewIdx + 2].Color = ConsoleSettings->AutoCompleteCommandColor;
		}
	}

	// misc commands
	{
		const int32 NewIdx = AutoCompleteList.AddDefaulted();
		AutoCompleteList[NewIdx].Command = FString("open 127.0.0.1");
		AutoCompleteList[NewIdx].Desc = FString("(opens connection to localhost)");
		AutoCompleteList[NewIdx].Color = ConsoleSettings->AutoCompleteCommandColor;
	}

#if STATS
	// stat commands
	{
		const TSet<FName>& StatGroupNames = FStatGroupGameThreadNotifier::Get().StatGroupNames;
		for (const FName& StatGroupName : StatGroupNames)
		{
			FString Command = FString("Stat ");
			Command += StatGroupName.ToString().RightChop(sizeof("STATGROUP_") - 1);

			int32 Idx = 0;
			for (; Idx < AutoCompleteList.Num(); ++Idx)
			{
				if (AutoCompleteList[Idx].Command == Command)
				{
					break;
				}
			}

			Idx = (Idx < AutoCompleteList.Num()) ? Idx : AutoCompleteList.AddDefaulted();
			AutoCompleteList[Idx].Command = Command;
			AutoCompleteList[Idx].Color = ConsoleSettings->AutoCompleteCommandColor;
		}
	}
#endif

	// Add all showflag commands.
	{
		struct FIterSink
		{
			FIterSink(TArray<FAutoCompleteCommand>& InAutoCompleteList)
				: AutoCompleteList(InAutoCompleteList)
			{
			}

			bool HandleShowFlag(uint32 InIndex, const FString& InName)
			{
				// Get localized name.
				FText LocName;
				FEngineShowFlags::FindShowFlagDisplayName(InName, LocName);

				int32 NewIdx = AutoCompleteList.AddDefaulted();
				AutoCompleteList[NewIdx].Command = TEXT("show ") + InName;
				AutoCompleteList[NewIdx].Desc = FString::Printf(TEXT("(toggles the %s showflag)"), *LocName.ToString());
				AutoCompleteList[NewIdx].Color = GetDefault<UConsoleSettings>()->AutoCompleteCommandColor;

				return true;
			}
			
			bool OnEngineShowFlag(uint32 InIndex, const FString& InName)
			{
				return HandleShowFlag(InIndex, InName);
			}

			bool OnCustomShowFlag(uint32 InIndex, const FString& InName)
			{
				return HandleShowFlag(InIndex, InName);
			}

			TArray<FAutoCompleteCommand>& AutoCompleteList;
		};

		FIterSink Sink(AutoCompleteList);
		FEngineShowFlags::IterateAllFlags(Sink);
	}

	// Add any commands from UConsole subclasses
	AugmentRuntimeAutoCompleteList(AutoCompleteList);

	AutoCompleteList.Shrink();

	// build the magic tree!
	for (int32 ListIdx = 0; ListIdx < AutoCompleteList.Num(); ListIdx++)
	{
		FString Command = AutoCompleteList[ListIdx].Command.ToLower();
		FAutoCompleteNode* Node = &AutoCompleteTree;
		for (int32 Depth = 0; Depth < Command.Len(); Depth++)
		{
			int32 Char = Command[Depth];
			int32 FoundNodeIdx = INDEX_NONE;
			TArray<FAutoCompleteNode*>& NodeList = Node->ChildNodes;
			for (int32 NodeIdx = 0; NodeIdx < NodeList.Num(); NodeIdx++)
			{
				if (NodeList[NodeIdx]->IndexChar == Char)
				{
					FoundNodeIdx = NodeIdx;
					Node = NodeList[FoundNodeIdx];
					NodeList[FoundNodeIdx]->AutoCompleteListIndices.Add(ListIdx);
#if UE_ENABLE_ARRAY_SLACK_TRACKING
					// Disable array slack tracking for Console system related allocations.  This needs to be called any time a reallocation occurs,
					// which in practical terms means any "Add" (although it's cheap if there wasn't a recent reallocation, a couple memory reads).
					// The auto-complete code (triggered when bringing up a console window to issue the slack report command) generates over a million
					// allocations, with over 10 MB cumulative slack memory, which ends up at the top of any slack report, and is debug related code
					// that we don't care about tracking.  If anyone wants to look at it for some reason, just remove these lines.
					NodeList[FoundNodeIdx]->AutoCompleteListIndices.GetAllocatorInstance().DisableSlackTracking();
#endif
					break;
				}
			}
			if (FoundNodeIdx == INDEX_NONE)
			{
				FAutoCompleteNode* NewNode = new FAutoCompleteNode(Char);
				NewNode->AutoCompleteListIndices.Add(ListIdx);
				Node->ChildNodes.Add(NewNode);
#if UE_ENABLE_ARRAY_SLACK_TRACKING
				NewNode->AutoCompleteListIndices.GetAllocatorInstance().DisableSlackTracking();
				Node->ChildNodes.GetAllocatorInstance().DisableSlackTracking();
#endif
				Node = NewNode;
			}
		}
	}
	bIsRuntimeAutoCompleteUpToDate = true;
	//PrintNode(&AutoCompleteTree);
#endif
}

void UEnhancedConsole::UpdateCompleteIndices(bool bIsSearchNarrowing /*= false*/)
{
	if (!bIsRuntimeAutoCompleteUpToDate)
	{
		BuildRuntimeAutoCompleteList(true);
	}

	// If we've just narrowed our search by appending characters to the end, yet we've already determined that
	// no console commands match our entry, then early out.  It's impossible to discover any new suggestions
	// by appending text.
	if (bIsSearchNarrowing && AutoComplete.IsEmpty() && CanEarlyOutOnSearchNarrowing())
	{
		return;
	}

	AutoComplete.Empty();
	AutoCompleteIndex = 0;
	AutoCompleteCursor = 0;

	if (TryPopulateArgumentSuggestions())
	{
		return;
	}

	if (EnhancedConsolePrivate::IsLegacyConsoleSearch())
	{
		// use the old autocomplete behaviour
		FAutoCompleteNode* Node = &AutoCompleteTree;
		FString LowerTypedStr = TypedStr.ToLower();
		int32 EndIdx = -1;
		for (int32 Idx = 0; Idx < TypedStr.Len(); Idx++)
		{
			int32 Char = LowerTypedStr[Idx];
			bool bFoundMatch = false;
			int32 BranchCnt = 0;
			for (int32 CharIdx = 0; CharIdx < Node->ChildNodes.Num(); CharIdx++)
			{
				BranchCnt += Node->ChildNodes[CharIdx]->ChildNodes.Num();
				if (Node->ChildNodes[CharIdx]->IndexChar == Char)
				{
					bFoundMatch = true;
					Node = Node->ChildNodes[CharIdx];
					break;
				}
			}
			if (!bFoundMatch)
			{
				if (!bAutoCompleteLocked && BranchCnt > 0)
				{
					// we're off the grid!
					return;
				}
				else
				{
					if (Idx < TypedStr.Len())
					{
						// if the first non-matching character is a space we might be adding parameters, stay on the last node we found so users can see the parameter info
						if (TypedStr[Idx] == TCHAR(' '))
						{
							EndIdx = Idx;
							break;
						}
						// there is more text behind the auto completed text, we don't need auto completion
						return;
					}
					else
					{
						break;
					}
				}
			}
		}
		if (Node != &AutoCompleteTree)
		{
			const TArray<int32>& Leaf = Node->AutoCompleteListIndices;

			for (uint32 i = 0, Num = (uint32)Leaf.Num(); i < Num; ++i)
			{
				// if we're adding parameters we want to make sure that we only display exact matches
				// ie Typing "Foo 5" should still show info for "Foo" but not for "FooBar"
				if (EndIdx < 0 || AutoCompleteList[Leaf[i]].Command.Len() == EndIdx)
				{
					AutoComplete.Add(AutoCompleteList[Leaf[i]]);
				}
			}
			AutoComplete.Sort();
		}
	}
	else if (!TypedStr.IsEmpty())
	{
		// search for any substring, not just the prefix
		static EnhancedConsolePrivate::FCheatTextFilter Filter(EnhancedConsolePrivate::FCheatTextFilter::FItemToStringArray::CreateStatic(&EnhancedConsolePrivate::CommandToStringArray));
		Filter.SetRawFilterText(FText::FromString(GetAutoCompleteSearchText(TypedStr)));

		AutoComplete.Reserve(AutoCompleteList.Num());
		for (const FAutoCompleteCommand& Command : AutoCompleteList)
		{
			if (Filter.PassesFilter(Command))
			{
				AutoComplete.Add(Command);
			}
		}

		SortAutoComplete();
	}
}

void UEnhancedConsole::SetAutoCompleteFromHistory()
{
	AutoCompleteIndex = 0;
	AutoCompleteCursor = 0;
	AutoComplete.Empty();

	for (int32 i = HistoryBuffer.Num() - 1; i >= 0; --i)
	{
		FAutoCompleteCommand Cmd;

		Cmd.Command = HistoryBuffer[i];
		Cmd.Color = ConsoleSettings->HistoryColor;
		Cmd.SetHistory();

		AutoComplete.Add(Cmd);
	}
#if !UE_BUILD_SHIPPING
	if (IsEnhancedConsoleEnabled())
	{
		AugmentAutoCompleteHistory(AutoComplete);
	}
#endif
}

void UEnhancedConsole::SetInputText(const FString& Text)
{
	TypedStr = Text;
#if !UE_BUILD_SHIPPING
	CommandInputError.Reset();
	AutoCompleteParameterSelectionStart = INDEX_NONE;
	AutoCompleteParameterSelectionEnd = INDEX_NONE;
	if (Text.IsEmpty())
	{
		InputExecutionPrefix.Reset();
		GeneratedAutoCompleteParameterHints.Reset();
		bSuppressAutoCompletePreview = false;
	}
#endif
}

void UEnhancedConsole::ConsoleCommand(const FString& Command)
{
	FString ExecutionCommand = Command;
#if !UE_BUILD_SHIPPING
	if (IsEnhancedConsoleEnabled() && !PrepareConsoleCommand(ExecutionCommand, CommandInputError))
	{
		UE_LOGF(LogConsoleResponse, Warning, "%ls", *CommandInputError);
		return;
	}
#endif

	// insert into history buffer
	{
		HistoryBuffer.Remove(ExecutionCommand);
		HistoryBuffer.Add(ExecutionCommand);

		NormalizeHistoryBuffer();
	}

	// Save the command history to the INI.
	SaveConfig();

	OutputText(FString::Printf(TEXT("\n>>> %s <<<"), *ExecutionCommand));

	UGameViewportClient* ViewportClient = GetOuterUGameViewportClient();
	if (ViewportClient == nullptr)
	{
		return;
	}

	UGameInstance* GameInstance = ViewportClient->GetGameInstance();
	APlayerController* TargetController = ConsoleTargetPlayer != nullptr ? ConsoleTargetPlayer->PlayerController : nullptr;
	if (TargetController != nullptr)
	{
		// If there is a console target player, execute the command in the player's context.
		TargetController->ConsoleCommand(ExecutionCommand);
	}
	else if (GameInstance && GameInstance->GetFirstLocalPlayerController())
	{
		// If there are any players, execute the command in the first local player's context.
		APlayerController* PC = GameInstance->GetFirstLocalPlayerController();
		PC->ConsoleCommand(ExecutionCommand);
	}
	else
	{
		// Otherwise, execute the command in the context of the viewport.
		ViewportClient->ConsoleCommand(ExecutionCommand);
	}
}

void UEnhancedConsole::AppendInputText(const FString& Text)
{
	FString TextMod = Text;
	int32 CurrentPos = 0;

	while (CurrentPos < TextMod.Len())
	{
		const int32 Character = static_cast<int32>(TextMod[CurrentPos]);

		// Omit all control characters
		if (Character < 0x20)
		{
			TextMod.RemoveAt(CurrentPos, EAllowShrinking::No);	// No reallocs
		}
		else
		{
			++CurrentPos;
		}
	}

#if !UE_BUILD_SHIPPING
	if (IsEnhancedConsoleEnabled())
	{
		if (TextMod.IsEmpty())
		{
			return;
		}

		bSuppressAutoCompletePreview = false;
		RemoveSelectedAutoCompleteParameter();
	}
#endif

	// If we already have text, and our insertion point is at the end, then we're appending this text.
	// Later, we'll pass this hint along to the autocomplete code, who uses it to potentially bypass a LOT of expensive code.
	const bool bIsAppending = (TypedStrPos > 0 && TypedStrPos == TypedStr.Len());

	SetInputText(
		FString::Format(TEXT("{0}{1}{2}"), { FStringView(TypedStr).Left(TypedStrPos), TextMod, FStringView(TypedStr).Right(TypedStr.Len() - TypedStrPos) }));

	SetCursorPos(TypedStrPos + TextMod.Len());

	UpdateCompleteIndices(bIsAppending);
	UpdatePrecompletedInputLine();
}

bool UEnhancedConsole::InputKey_InputLine(FInputDeviceId DeviceId, FKey Key, EInputEvent Event, float AmountDepressed, bool bGamepad)
{
	if (Event == IE_Pressed)
	{
		bCaptureKeyInput = false;
	}

	// cycle between console states
	bool bModifierDown = bCtrl;
	FModifierKeysState KeyState = FSlateApplication::Get().GetModifierKeys();
	bModifierDown |= KeyState.IsAltDown() || KeyState.IsCommandDown() || KeyState.IsShiftDown() || KeyState.IsControlDown();
	if (GetDefault<UInputSettings>()->ConsoleKeys.Contains(Key) && Event == IE_Pressed && !bModifierDown)
	{
		if (ConsoleState == EnhancedConsolePrivate::NAME_Typing)
		{
			FakeGotoState(EnhancedConsolePrivate::NAME_Open);
			bCaptureKeyInput = true;
		}
		else if (ConsoleState == EnhancedConsolePrivate::NAME_Open)
		{
			FakeGotoState(NAME_None);
			bCaptureKeyInput = true;
		}
		else if (ConsoleState == NAME_None)
		{
			FakeGotoState(EnhancedConsolePrivate::NAME_Typing);
			bCaptureKeyInput = true;
		}
		return true;
	}

	auto DecrementCursor = [this]()
	{
		if (AutoCompleteCursor > 0)
		{
			// move cursor within displayed region
			--AutoCompleteCursor;
		}
		else
		{
			// can we scroll?
			if (AutoCompleteIndex > 0)
			{
				--AutoCompleteIndex;
			}
			else
			{
				// wrap around
				AutoCompleteIndex = FMath::Max(0, AutoComplete.Num() - (int32)EnhancedConsolePrivate::MAX_AUTOCOMPLETION_LINES - 1);
				if (AutoComplete.Num() <= EnhancedConsolePrivate::MAX_AUTOCOMPLETION_LINES)
				{
					AutoCompleteCursor = AutoComplete.Num() + AutoCompleteCursor - 1;
				}
				else
				{
					// skip the "x more matches" line when wrapping
					AutoCompleteIndex++;
					AutoCompleteCursor = EnhancedConsolePrivate::MAX_AUTOCOMPLETION_LINES + AutoCompleteCursor - 1;
				}
			}
			bAutoCompleteLocked = false;
		}
	};

	auto IncrementCursor = [this]()
	{
		if (AutoCompleteCursor + 1 < FMath::Min((int32)EnhancedConsolePrivate::MAX_AUTOCOMPLETION_LINES, AutoComplete.Num()))
		{
			// move cursor within displayed region
			++AutoCompleteCursor;
		}
		else
		{
			// can be negative
			int32 ScrollRegionSize = AutoComplete.Num() - (int32)EnhancedConsolePrivate::MAX_AUTOCOMPLETION_LINES;

			// can we scroll?
			if (AutoCompleteIndex < ScrollRegionSize)
			{
				++AutoCompleteIndex;
			}
			else
			{
				// wrap around
				AutoCompleteIndex = AutoCompleteCursor = 0;
			}
		}
	};

	auto FindWordBreak = [](const FString& Str, uint32 StartPos, ESearchDir::Type Direction)
	{
		// find the nearest '.' or ' '
		int32 SpacePos = Str.Find(TEXT(" "), ESearchCase::CaseSensitive, Direction, StartPos);
		int32 PeriodPos = Str.Find(TEXT("."), ESearchCase::CaseSensitive, Direction, StartPos);
		if (Direction == ESearchDir::FromEnd)
		{
			return FMath::Max(SpacePos, PeriodPos);
		}
		else
		{ 
			int32 Result = SpacePos < 0 ? PeriodPos : (PeriodPos < 0 ? SpacePos : FMath::Min(SpacePos, PeriodPos));
			Result = Result == INDEX_NONE ? Str.Len() : Result;
			return Result;
		}
	};

	// if user input is open
	if (ConsoleState != NAME_None)
	{
#if !UE_BUILD_SHIPPING
		if (IsEnhancedConsoleEnabled() && (Event == IE_Pressed || Event == IE_Repeat))
		{
			// Tab accepts the highlighted row; only arrow keys change which command is highlighted.
			if (Key == EKeys::Tab)
			{
				bCaptureKeyInput = true;
				if (bShift)
				{
					CycleConsoleTarget();
					return true;
				}

				if (AutoCompleteParameterSelectionStart != INDEX_NONE || SelectAutoCompleteParameter())
				{
					return true;
				}

				if (!AutoComplete.IsEmpty())
				{
					SetInputLineFromAutoComplete();
					return true;
				}

				if (!TypedStr.IsEmpty())
				{
					return true;
				}
			}

			if (Key == EKeys::BackSpace || Key == EKeys::Delete)
			{
				bool bCursorWasInParameter = false;
				const bool bRemoved = RemoveGeneratedAutoCompleteParameters(bCursorWasInParameter);
				bSuppressAutoCompletePreview = true;
				if (bRemoved && bCursorWasInParameter)
				{
					UpdateCompleteIndices();
					UpdatePrecompletedInputLine();
					bCaptureKeyInput = true;
					return true;
				}
			}

			if (Key == EKeys::Left || Key == EKeys::Right || Key == EKeys::Home || Key == EKeys::End)
			{
				AutoCompleteParameterSelectionStart = INDEX_NONE;
				AutoCompleteParameterSelectionEnd = INDEX_NONE;
			}
		}
#endif

		if (ProcessControlKey(Key, Event))
		{
			return true;
		}
		else if (ProcessShiftKey(Key, Event))
		{
			return true;
		}
		else if (bGamepad)
		{
			return false;
		}
		else if (Key == EKeys::Escape && Event == IE_Released)
		{
			if (!TypedStr.IsEmpty())
			{
				SetInputText("");
				SetCursorPos(0);

				AutoCompleteIndex = 0;
				AutoCompleteCursor = 0;
				PrecompletedInputLine = FString();
				LastAutoCompletedCommand = nullptr;
				AutoComplete.Empty();
				bAutoCompleteLocked = false;

				return true;
			}
			else
			{
				FakeGotoState(NAME_None);
			}

			return true;
		}
		else if (Key == EKeys::Enter && Event == IE_Released)
		{
			if (!TypedStr.IsEmpty())
			{
				// Make a local copy of the string.
				FString Temp = TypedStr;

#if !UE_BUILD_SHIPPING
				const bool bUsingEnhancedConsole = IsEnhancedConsoleEnabled();
				if (bUsingEnhancedConsole)
				{
					ConsoleCommand(Temp);
					if (!CommandInputError.IsEmpty())
					{
						return true;
					}
				}
#endif

				SetInputText(TEXT(""));
				SetCursorPos(0);

#if !UE_BUILD_SHIPPING
				if (!bUsingEnhancedConsole)
				{
					ConsoleCommand(Temp);
				}
#else
				ConsoleCommand(Temp);
#endif

				//OutputText( Localize("Errors","Exec","Core") );

				OutputText(TEXT(""));

				if (ConsoleState == EnhancedConsolePrivate::NAME_Typing)
				{
					// close after each command when in typing mode (single line)
					FakeGotoState(NAME_None);
				}

				UpdateCompleteIndices();
			}
			else
			{
				FakeGotoState(NAME_None);
			}

			// A command was executed and/or the console closed, discard the most recent autocomplete info
			PrecompletedInputLine = FString();
			LastAutoCompletedCommand = nullptr;

			return true;
		}
		else if (Event != IE_Pressed && Event != IE_Repeat)
		{
			if (!bGamepad)
			{
				return	Key != EKeys::LeftMouseButton
					&&	Key != EKeys::MiddleMouseButton
					&&	Key != EKeys::RightMouseButton;
			}
			return false;
		}
		else if (Key == EKeys::Up || (Key == EKeys::Tab && bShift))
		{
#if !UE_BUILD_SHIPPING
			if (Key == EKeys::Tab && IsEnhancedConsoleEnabled() && SelectAutoCompleteParameter(true))
			{
				bCaptureKeyInput = true;
				return true;
			}
#endif

			if (!bCtrl)
			{
				if (AutoComplete.Num())
				{

					if (Key == EKeys::Tab)
					{
						bCaptureKeyInput = true;
					}

					if (ConsoleSettings->bOrderTopToBottom)
					{
						DecrementCursor();
					}
					else
					{
						IncrementCursor();
					}
				}
				else
				{
					SetAutoCompleteFromHistory();
				}
				SetInputLineFromAutoComplete();
			}
		}
		else if (Key == EKeys::Down || (Key == EKeys::Tab && !bShift))
		{
#if !UE_BUILD_SHIPPING
			if (Key == EKeys::Tab && IsEnhancedConsoleEnabled() && SelectAutoCompleteParameter())
			{
				bCaptureKeyInput = true;
				return true;
			}
#endif

			if (!bCtrl)
			{
				if (AutoComplete.Num())
				{
					bool bScroll = AutoComplete.Num() > 1;

					if (Key == EKeys::Tab)
					{
						bCaptureKeyInput = true;

						// If this is a repeated tab press, we want to scroll. Otherwise complete the current command
						bScroll = bScroll && LastAutoCompletedCommand == TypedStr;
					}

					if (bScroll)
					{
						if (ConsoleSettings->bOrderTopToBottom)
						{
							IncrementCursor();
						}
						else
						{
							DecrementCursor();
						}
					}
				}
				else
				{
					SetAutoCompleteFromHistory();
				}

				SetInputLineFromAutoComplete();
			}
			return true;
		}
		else if (Key == EKeys::BackSpace)
		{
			if (TypedStrPos > 0)
			{
				int32 NewPos;
				if (bCtrl)
				{
					NewPos = FMath::Max(0, FindWordBreak(TypedStr, TypedStrPos, ESearchDir::FromEnd));
				}
				else
				{
					NewPos = TypedStrPos - 1;
				}

				SetInputText(
					FString::Format(TEXT("{0}{1}"), { FStringView(TypedStr).Left(NewPos), FStringView(TypedStr).Right(TypedStr.Len() - TypedStrPos) }));

				SetCursorPos(NewPos);

				// Update autocomplete
				UpdateCompleteIndices();
				UpdatePrecompletedInputLine();

				// unlock auto-complete (@todo - track the lock position so we don't bother unlocking under bogus cases)
				bAutoCompleteLocked = false;
			}
			bCaptureKeyInput = true;

			return true;
		}
		else if (Key == EKeys::Delete)
		{
			if (TypedStrPos < TypedStr.Len())
			{
				int32 RightStart;
				if (bCtrl)
				{
					RightStart = FindWordBreak(TypedStr, TypedStrPos + 1, ESearchDir::FromStart);
				}
				else
				{
					RightStart = TypedStrPos + 1;
				}

				SetInputText(
					FString::Format(TEXT("{0}{1}"), { FStringView(TypedStr).Left(TypedStrPos), FStringView(TypedStr).Right(TypedStr.Len() - RightStart) }));

				// Update autocomplete
				UpdateCompleteIndices();
				UpdatePrecompletedInputLine();
			}
			return true;
		}
		else if (Key == EKeys::Left)
		{
			int32 NewPos;
			if (bCtrl)
			{
				NewPos = FMath::Min(FindWordBreak(TypedStr, FMath::Max(0, TypedStrPos - 1), ESearchDir::FromEnd) + 1, TypedStr.Len());
			}
			else
			{
				NewPos = FMath::Max(0, TypedStrPos - 1);
			}
			SetCursorPos(NewPos);
			return true;
		}
		else if (Key == EKeys::Right)
		{
			int32 NewPos;
			if (bCtrl)
			{
				NewPos = FindWordBreak(TypedStr, FMath::Min(TypedStrPos + 1, TypedStr.Len()), ESearchDir::FromStart);
			}
			else
			{
				NewPos = FMath::Min(TypedStr.Len(), TypedStrPos + 1);
			}
			SetCursorPos(NewPos);
			return true;
		}
		else if (Key == EKeys::Home)
		{
			SetCursorPos(0);
			return true;
		}
		else if (Key == EKeys::End)
		{
			SetCursorPos(TypedStr.Len());
			return true;
		}
	}

	return false;
}

void UEnhancedConsole::SetInputLineFromAutoComplete()
{
	if (AutoComplete.Num() > 0)
	{
		const int32 Index = AutoCompleteIndex + (AutoCompleteCursor >= 0 ? AutoCompleteCursor : 0);
		const FAutoCompleteCommand Cmd = AutoComplete[Index];

#if !UE_BUILD_SHIPPING
		bSuppressAutoCompletePreview = false;
		SetInputText(BuildAutoCompleteInput(Cmd, TypedStr));
		if (IsEnhancedConsoleEnabled())
		{
			// A recalled entry owns the destination too, or the previous one stays latched and cannot be changed.
			InputExecutionPrefix = FString(Cmd.GetExecutionPrefix());

			if (!Cmd.IsHistory())
			{
				GeneratedAutoCompleteParameterHints = Cmd.ParameterHints;
			}
		}
#else
		TypedStr = Cmd.Command;
#endif
		SetCursorPos(TypedStr.Len());
		bAutoCompleteLocked = true;

		PrecompletedInputLine = TypedStr;
		LastAutoCompletedCommand = TypedStr;
#if !UE_BUILD_SHIPPING
		if (IsEnhancedConsoleEnabled())
		{
			SetCursorPos(0);
			if (!SelectAutoCompleteParameter())
			{
				SetCursorPos(TypedStr.Len());
			}
		}
#endif
	}
}

void UEnhancedConsole::UpdatePrecompletedInputLine()
{
	// Set the full command text for the user input if they were to autocomplete it with tab
	if (AutoComplete.Num() > 0)
	{
		const int32 Index = AutoCompleteIndex + (AutoCompleteCursor >= 0 ? AutoCompleteCursor : 0);
		const FAutoCompleteCommand& Cmd = AutoComplete[Index];
#if !UE_BUILD_SHIPPING
		PrecompletedInputLine = bSuppressAutoCompletePreview && IsEnhancedConsoleEnabled() ? FString() : BuildAutoCompleteInput(Cmd, TypedStr);
#else
		PrecompletedInputLine = Cmd.Command;
#endif
	}
	else
	{
		// Input buffer cleared, or the user is typing some nonexistent command
		PrecompletedInputLine = FString();
	}
}

void UEnhancedConsole::PostRender_Console(UCanvas* Canvas)
{
	if (ConsoleState == NAME_None)
	{
		return;
	}

#if !UE_BUILD_SHIPPING
	// Enhanced Console is the optional console mode with target badges, argument checks, and variable values.
	if (IsEnhancedConsoleEnabled())
	{
		RefreshConsoleVariableValues();
	}
#endif

	Canvas->ApplySafeZoneTransform();

	if (ConsoleState == EnhancedConsolePrivate::NAME_Typing)
	{
		PostRender_Console_Typing(Canvas);
	}
	else if (ConsoleState == EnhancedConsolePrivate::NAME_Open)
	{
		PostRender_Console_Open(Canvas);
	}

	Canvas->PopSafeZoneTransform();
}

void UEnhancedConsole::PostRender_InputLine(UCanvas* Canvas, FIntPoint UserInputLinePos)
{
	if (Canvas == nullptr || GEngine == nullptr || DefaultTexture_Black == nullptr || DefaultTexture_White == nullptr)
	{
		return;
	}

	float xl, yl;

	const FString TypedInputText = FString::Printf(TEXT("%s%s"), *EnhancedConsolePrivate::ConsoleDefs::LeadingInputText, *TypedStr);
#if !UE_BUILD_SHIPPING
	const FString PrecompletedInputText = PrecompletedInputLine.IsEmpty() ? FString() : IsEnhancedConsoleEnabled() && !PrecompletedInputLine.StartsWith(TypedStr) ? TEXT(" -> ") + PrecompletedInputLine : PrecompletedInputLine.RightChop(TypedStr.Len());
#else
	const FString PrecompletedInputText = !PrecompletedInputLine.IsEmpty() ? PrecompletedInputLine.RightChop(TypedStr.Len()) : FString();
#endif

	const float DPIScale = Canvas->GetDPIScale();

	// use the smallest font
	UFont* Font = GEngine->GetSmallFont();
	if (Font == nullptr || DPIScale <= 0.0f)
	{
		return;
	}

	// determine the size of the input line
	float TextScale = 1.0f;
	float ColumnGap = EnhancedConsolePrivate::ConsoleDefs::AutocompleteGap;
#if !UE_BUILD_SHIPPING
	FConsoleStyleOverrides ConsoleStyleOverrides;
	if (IsEnhancedConsoleEnabled())
	{
		ConsoleStyleOverrides = GetConsoleStyleOverrides();
		TextScale = ConsoleStyleOverrides.TextScale;
		const float Padding = ConsoleStyleOverrides.DescriptionPadding;
		ColumnGap = FMath::IsFinite(Padding) ? FMath::Max(0.0f, Padding) * 2.0f + 1.0f : EnhancedConsolePrivate::ConsoleDefs::AutocompleteGap;
	}
#endif
	Canvas->StrLen(Font, TypedInputText, xl, yl, bDPIAwareStringMeasurement);
	xl *= TextScale / DPIScale;
	yl *= TextScale / DPIScale;

	float InputTextOffset = 0.0f;
	float TargetWidth = 0.0f;
	float ValueColumnWidth = 0.0f;
#if !UE_BUILD_SHIPPING
	if (IsEnhancedConsoleEnabled())
	{
		float ServerWidth = 0.0f;
		float ClientWidth = 0.0f;
		float LabelHeight = 0.0f;
		Canvas->StrLen(Font, TEXT("Server"), ServerWidth, LabelHeight, bDPIAwareStringMeasurement);
		Canvas->StrLen(Font, TEXT("Client"), ClientWidth, LabelHeight, bDPIAwareStringMeasurement);
		TargetWidth = FMath::Max(ServerWidth, ClientWidth) * TextScale / DPIScale + EnhancedConsolePrivate::ConsoleDefs::AutocompleteGap;
		InputTextOffset = TargetWidth + EnhancedConsolePrivate::ConsoleDefs::AutocompleteGap;
		if (AutoComplete.ContainsByPredicate([](const FAutoCompleteCommand& Entry) { return Entry.bIsConsoleVariable; }))
		{
			ValueColumnWidth = Canvas->ClipX * ConsoleStyleOverrides.ValueColumnWidthFraction;
		}
	}
#endif

	float ClipX = Canvas->ClipX;
	float ClipY = Canvas->ClipY;

	// Background
	FLinearColor BackgroundColor = EnhancedConsolePrivate::ConsoleDefs::AutocompleteBackgroundColor.ReinterpretAsLinear();
	BackgroundColor.A = ConsoleSettings->BackgroundOpacityPercentage / 100.0f;
	FCanvasTileItem ConsoleTile(FVector2D(UserInputLinePos.X, UserInputLinePos.Y - 6 - yl), DefaultTexture_Black->GetResource(), FVector2D(ClipX, yl + 6), FVector2D(0.0f, 0.0f), FVector2D(1.0f, 1.0f), BackgroundColor);

	// Preserve alpha to allow single-pass composite
	ConsoleTile.BlendMode = SE_BLEND_AlphaBlend;

	Canvas->DrawItem(ConsoleTile);

	// Separator line
	ConsoleTile.SetColor(EnhancedConsolePrivate::ConsoleDefs::BorderColor);
	ConsoleTile.Texture = DefaultTexture_White->GetResource();
	ConsoleTile.Size = FVector2D(ClipX, 2.0f);
	Canvas->DrawItem(ConsoleTile);

	// Currently typed string
#if !UE_BUILD_SHIPPING
	if (IsEnhancedConsoleEnabled())
	{
		bool bInputTargetsServer = !InputExecutionPrefix.IsEmpty();
		if (!bInputTargetsServer)
		{
			const int32 SelectedIndex = AutoCompleteIndex + FMath::Max(0, AutoCompleteCursor);
			if (AutoComplete.IsValidIndex(SelectedIndex) && !AutoComplete[SelectedIndex].IsHistory())
			{
				bInputTargetsServer = AutoComplete[SelectedIndex].bUsesCheatPrefix;
			}
		}

		UE::ConsoleCompletion::DrawTarget(Canvas, Font, FVector2D(UserInputLinePos.X, UserInputLinePos.Y - 3 - yl), FVector2D(TargetWidth, yl), bInputTargetsServer, TextScale);
	}

	if (IsEnhancedConsoleEnabled() && AutoCompleteParameterSelectionStart != INDEX_NONE && AutoCompleteParameterSelectionEnd <= TypedStr.Len())
	{
		float SelectionLeft = 0.0f;
		float SelectionWidth = 0.0f;
		float SelectionHeight = 0.0f;
		Canvas->StrLen(Font, EnhancedConsolePrivate::ConsoleDefs::LeadingInputText + TypedStr.Left(AutoCompleteParameterSelectionStart), SelectionLeft, SelectionHeight, bDPIAwareStringMeasurement);
		Canvas->StrLen(Font, TypedStr.Mid(AutoCompleteParameterSelectionStart, AutoCompleteParameterSelectionEnd - AutoCompleteParameterSelectionStart), SelectionWidth, SelectionHeight, bDPIAwareStringMeasurement);
		FCanvasTileItem SelectionTile(FVector2D(UserInputLinePos.X + InputTextOffset + SelectionLeft * TextScale / DPIScale, UserInputLinePos.Y - 3 - yl), DefaultTexture_White->GetResource(), FVector2D(SelectionWidth * TextScale / DPIScale, yl), EnhancedConsolePrivate::ConsoleDefs::CursorLineColor);
		Canvas->DrawItem(SelectionTile);
	}
#endif

	FText Str = FText::FromString(TypedInputText);
	FCanvasTextItem ConsoleText(FVector2D(UserInputLinePos.X + InputTextOffset, UserInputLinePos.Y - 3 - yl), Str, Font, ConsoleSettings->InputColor);
	ConsoleText.Scale = FVector2D(TextScale, TextScale);
	ConsoleText.EnableShadow(FLinearColor::Black);
#if !UE_BUILD_SHIPPING
	if (IsEnhancedConsoleEnabled() && !GeneratedAutoCompleteParameterHints.IsEmpty())
	{
		float InputPenX = UserInputLinePos.X + InputTextOffset;
		const float InputPenY = UserInputLinePos.Y - 3 - yl;
		const bool bMeasureDPI = bDPIAwareStringMeasurement;
		auto DrawInputSegment = [Canvas, Font, &ConsoleText, &InputPenX, InputPenY, TextScale, DPIScale, bMeasureDPI](const FString& Segment, FColor Color)
		{
			if (Segment.IsEmpty())
			{
				return;
			}

			ConsoleText.Text = FText::FromString(Segment);
			ConsoleText.SetColor(Color);
			Canvas->DrawItem(ConsoleText, InputPenX, InputPenY);
			float SegmentWidth = 0.0f;
			float SegmentHeight = 0.0f;
			Canvas->StrLen(Font, Segment, SegmentWidth, SegmentHeight, bMeasureDPI);
			InputPenX += SegmentWidth * TextScale / DPIScale;
		};

		int32 SegmentStart = 0;
		int32 SearchStart = 0;
		int32 SlotStart = INDEX_NONE;
		int32 SlotEnd = INDEX_NONE;
		while (UE::ConsoleCompletion::FindParameter(TypedInputText, SearchStart, SlotStart, SlotEnd))
		{
			const FString SlotText = TypedInputText.Mid(SlotStart, SlotEnd - SlotStart);
			if (GeneratedAutoCompleteParameterHints.Contains(SlotText))
			{
				DrawInputSegment(TypedInputText.Mid(SegmentStart, SlotStart - SegmentStart), ConsoleSettings->InputColor);
				DrawInputSegment(SlotText, ConsoleStyleOverrides.PlaceholderColor);
				SegmentStart = SlotEnd;
			}

			SearchStart = SlotEnd;
		}

		DrawInputSegment(TypedInputText.Mid(SegmentStart), ConsoleSettings->InputColor);
	}
	else
#endif
	{
		Canvas->DrawItem(ConsoleText);
	}

	// Precompleted remainder of the typed string (faded out)
	if (!PrecompletedInputText.IsEmpty())
	{
#if !UE_BUILD_SHIPPING
		ConsoleText.SetColor(IsEnhancedConsoleEnabled() ? ConsoleStyleOverrides.PlaceholderColor : ConsoleSettings->AutoCompleteFadedColor);
#else
		ConsoleText.SetColor(ConsoleSettings->AutoCompleteFadedColor);
#endif
		ConsoleText.Text = FText::FromString(PrecompletedInputText);
		Canvas->DrawItem(ConsoleText, UserInputLinePos.X + InputTextOffset + xl, UserInputLinePos.Y - 3 - yl);
	}

	// Draw the autocomplete elements
	if (AutoComplete.Num() > 0)
	{
		int32 StartIdx = AutoCompleteIndex;
		if (StartIdx < 0)
		{
			StartIdx = FMath::Max(0, AutoComplete.Num() + StartIdx);
		}

		Canvas->StrLen(Font, *EnhancedConsolePrivate::ConsoleDefs::LeadingInputText, xl, yl, bDPIAwareStringMeasurement);
		xl *= TextScale / DPIScale;
		yl *= TextScale / DPIScale;

		float y = UserInputLinePos.Y - 6.0f - (yl * 2.0f);

		// Set the background color/texture of the auto-complete section
		FLinearColor AutoCompleteBackgroundColor = EnhancedConsolePrivate::ConsoleDefs::AutocompleteBackgroundColor;
		AutoCompleteBackgroundColor.A = ConsoleSettings->BackgroundOpacityPercentage / 100.0f;
		ConsoleTile.SetColor(AutoCompleteBackgroundColor);
		ConsoleTile.Texture = DefaultTexture_White->GetResource();

		// wasteful memory allocations but when typing in a console command this is fine
		TArray<const FAutoCompleteCommand*> AutoCompleteElements;
		// to avoid memory many allocations
		AutoCompleteElements.Empty(EnhancedConsolePrivate::MAX_AUTOCOMPLETION_LINES + 1);

		float MaxLeftWidth = 0;
		float MaxRightWidth = 0;
		for (int32 MatchIdx = 0; MatchIdx < EnhancedConsolePrivate::MAX_AUTOCOMPLETION_LINES && MatchIdx < AutoComplete.Num(); MatchIdx++)
		{
			const FAutoCompleteCommand& Cmd = AutoComplete[StartIdx + MatchIdx];
			AutoCompleteElements.Add(&Cmd);

			// Find the longest command and the longest description for left-justification of the descriptions
			float CmdLenX, CmdLenY;
			FString DisplayCommand = Cmd.GetLeft();
#if !UE_BUILD_SHIPPING
			if (IsEnhancedConsoleEnabled() && !Cmd.SearchCommand.IsEmpty())
			{
				DisplayCommand = Cmd.IsHistory() ? Cmd.Command : Cmd.SearchCommand;
				if (Cmd.IsHistory())
				{
					DisplayCommand.RemoveFromStart(FString(Cmd.GetExecutionPrefix()));
				}
			}
#endif
			Canvas->StrLen(Font, DisplayCommand, CmdLenX, CmdLenY, bDPIAwareStringMeasurement);
			CmdLenX *= TextScale / DPIScale;
			CmdLenY *= TextScale / DPIScale;
			MaxLeftWidth = FMath::Max(MaxLeftWidth, CmdLenX + InputTextOffset);
			if (!Cmd.Desc.IsEmpty())
			{
				float DescLenX, DescLenY;
				Canvas->StrLen(Font, Cmd.GetRight(), DescLenX, DescLenY, bDPIAwareStringMeasurement);
				DescLenX *= TextScale / DPIScale;
				DescLenY *= TextScale / DPIScale;
				MaxRightWidth = FMath::Max(MaxRightWidth, ColumnGap + DescLenX);
			}
		}

		// Display a message if there were more matches
		if (AutoComplete.Num() > EnhancedConsolePrivate::MAX_AUTOCOMPLETION_LINES)
		{
			static FAutoCompleteCommand MoreMatchesLine;

			MoreMatchesLine.Command = FString::Printf(TEXT("[%i more matches]"), (AutoComplete.Num() - EnhancedConsolePrivate::MAX_AUTOCOMPLETION_LINES));
			MoreMatchesLine.Color = ConsoleSettings->AutoCompleteFadedColor;
			AutoCompleteElements.Add(&MoreMatchesLine);
		}

		// background rectangle behind auto completion
		float MaxWidth = (MaxLeftWidth + MaxRightWidth + ValueColumnWidth);
#if !UE_BUILD_SHIPPING
		if (IsEnhancedConsoleEnabled())
		{
			MaxWidth = FMath::Min(MaxWidth, FMath::Max(0.0f, ClipX - UserInputLinePos.X - xl - EnhancedConsolePrivate::ConsoleDefs::AutocompleteGap));
		}
#endif
		float Height = AutoCompleteElements.Num() * yl;
		int32 Border = 4;

		// dark inner part
		ConsoleTile.Size = FVector2D(MaxWidth + 2 * Border, Height + 2 * Border);
		ConsoleTile.SetColor(AutoCompleteBackgroundColor);

		// Preserve alpha to allow single-pass composite
		ConsoleTile.BlendMode = SE_BLEND_AlphaBlend;

		Canvas->DrawItem(ConsoleTile, UserInputLinePos.X + xl - Border, y + yl - Height - Border);

		// white border
		FCanvasBoxItem ConsoleOutline(ConsoleTile.Position, FVector2D(MaxWidth + 2 * Border, Height + 2 * Border));
		ConsoleOutline.SetColor(EnhancedConsolePrivate::ConsoleDefs::BorderColor);
		ConsoleOutline.BlendMode = SE_BLEND_Opaque;
		Canvas->DrawItem(ConsoleOutline, UserInputLinePos.X + xl - Border, y + yl - Height - Border);

		// auto completion elements
		auto DrawElement = [&](const FAutoCompleteCommand& AutoCompleteElement, int32 i, int32 Num)
		{
			const bool bCursorLineColor = (i == AutoCompleteCursor);
			const bool bMoreMatches = (Num > EnhancedConsolePrivate::MAX_AUTOCOMPLETION_LINES && i == Num - 1);
			const bool bHistory = AutoCompleteElement.IsHistory();
			int CmdXOffset = 0;

			FColor LeftC = AutoCompleteElement.Color;
			FColor RightC = ConsoleSettings->AutoCompleteFadedColor;

			if (bCursorLineColor)
			{
				ConsoleTile.Size = FVector2D(MaxWidth, yl);
				ConsoleTile.SetColor(EnhancedConsolePrivate::ConsoleDefs::CursorLineColor);
				ConsoleTile.BlendMode = SE_BLEND_Opaque;
				Canvas->DrawItem(ConsoleTile, UserInputLinePos.X + xl, y);
				LeftC = EnhancedConsolePrivate::ConsoleDefs::CursorColor;
			}

			if (bHistory
#if !UE_BUILD_SHIPPING
				&& !IsEnhancedConsoleEnabled()
#endif
			)
			{
				// > HistoryElement has the strings swapped so we need to swap the colors
				Swap(LeftC, RightC);
			}

			float CommandWidth, CommandHeight;
			Canvas->StrLen(Font, AutoCompleteElement.Command, CommandWidth, CommandHeight, bDPIAwareStringMeasurement);
			CommandWidth *= TextScale / DPIScale;
			CommandHeight *= TextScale / DPIScale;

			if (bMoreMatches)
			{
				// Center the "x more matches" line, unless that would put it further right than the descriptions
				CmdXOffset = FMath::Min((MaxWidth / 2) - (CommandWidth / 2), MaxLeftWidth + EnhancedConsolePrivate::ConsoleDefs::AutocompleteGap);
			}

			FString DisplayCommand = AutoCompleteElement.GetLeft();
#if !UE_BUILD_SHIPPING
			if (IsEnhancedConsoleEnabled() && !bMoreMatches)
			{
				const bool bServer = AutoCompleteElement.bUsesCheatPrefix;
				UE::ConsoleCompletion::DrawTarget(Canvas, Font, FVector2D(UserInputLinePos.X + xl, y), FVector2D(TargetWidth, yl), bServer, TextScale);
				CmdXOffset += FMath::RoundToInt(InputTextOffset);
				if (!AutoCompleteElement.SearchCommand.IsEmpty())
				{
					DisplayCommand = bHistory ? AutoCompleteElement.Command : AutoCompleteElement.SearchCommand;
					if (bHistory)
					{
						DisplayCommand.RemoveFromStart(FString(AutoCompleteElement.GetExecutionPrefix()));
					}
				}
			}
#endif
			ConsoleText.SetColor(LeftC);
			ConsoleText.Text = FText::FromString(DisplayCommand);
			Canvas->DrawItem(ConsoleText, UserInputLinePos.X + CmdXOffset + xl, y);

			FString Description = AutoCompleteElement.GetRight();
#if !UE_BUILD_SHIPPING
			Description.ReplaceInline(TEXT("\r"), TEXT(""));
			Description.TrimStartAndEndInline();
			int32 LineBreak = INDEX_NONE;
			if (Description.FindChar(TEXT('\n'), LineBreak))
			{
				Description.LeftInline(LineBreak);
			}
#endif

			float DescriptionWidth, DescriptionHeight;
			Canvas->StrLen(Font, Description, DescriptionWidth, DescriptionHeight, bDPIAwareStringMeasurement);
			DescriptionWidth *= TextScale / DPIScale;
			DescriptionHeight *= TextScale / DPIScale;
			
			float DescriptionX = UserInputLinePos.X + xl + ColumnGap;
			float DescriptionOverflow = DescriptionX + MaxLeftWidth + DescriptionWidth - Canvas->SizeX;

#if !UE_BUILD_SHIPPING
			if (IsEnhancedConsoleEnabled())
			{
				DescriptionX += MaxLeftWidth;
				Description = UE::ConsoleCompletion::FitText(Canvas, Font, Description, FMath::Max(0.0f, UserInputLinePos.X + xl + MaxWidth - ValueColumnWidth - DescriptionX - EnhancedConsolePrivate::ConsoleDefs::AutocompleteGap) * DPIScale, bDPIAwareStringMeasurement, TextScale);
				if (!Description.IsEmpty())
				{
					FCanvasLineItem Divider(FVector2D(DescriptionX - ColumnGap / 2.0f, y), FVector2D(DescriptionX - ColumnGap / 2.0f, y + yl));
					Divider.SetColor(EnhancedConsolePrivate::ConsoleDefs::BorderColor);
					Canvas->DrawItem(Divider);
				}
			}
			else
#endif
			if (DescriptionOverflow > 0)
			{
				// Horizontal overflow due to low resolution or an overly long description; forgo justification
				DescriptionX = FMath::Max(DescriptionX + CommandWidth, DescriptionX + MaxLeftWidth - DescriptionOverflow);
			}
			else
			{
				DescriptionX += MaxLeftWidth;
			}

			ConsoleText.SetColor(RightC);
			ConsoleText.Text = FText::FromString(Description);
			Canvas->DrawItem(ConsoleText, DescriptionX, y);
#if !UE_BUILD_SHIPPING
			if (IsEnhancedConsoleEnabled() && AutoCompleteElement.bIsConsoleVariable)
			{
				FString Value;
				FString DefaultValue;
				bool bAvailable = false;
				const bool bKnown = GetCachedConsoleVariableValue(AutoCompleteElement.Command, Value, DefaultValue, bAvailable);
				const FString ValueText = bKnown ? bAvailable ? TEXT("= ") + Value : TEXT("n/a") : TEXT("...");
				const FString FittedValue = UE::ConsoleCompletion::FitText(Canvas, Font, ValueText, FMath::Max(0.0f, ValueColumnWidth - EnhancedConsolePrivate::ConsoleDefs::AutocompleteGap) * DPIScale, bDPIAwareStringMeasurement, TextScale);
				float ValueWidth = 0.0f;
				float ValueHeight = 0.0f;
				Canvas->StrLen(Font, FittedValue, ValueWidth, ValueHeight, bDPIAwareStringMeasurement);
				ConsoleText.SetColor(bKnown && bAvailable && UE::ConsoleCompletion::ValueChanged(AutoCompleteElement, Value, DefaultValue) ? FLinearColor::Yellow : FLinearColor(ConsoleSettings->InputColor));
				ConsoleText.Text = FText::FromString(FittedValue);
				Canvas->DrawItem(ConsoleText, UserInputLinePos.X + xl + MaxWidth - ValueWidth * TextScale / DPIScale - EnhancedConsolePrivate::ConsoleDefs::AutocompleteGap, y);
			}
#endif
			y -= yl;
		};

		if (ConsoleSettings->bOrderTopToBottom)
		{
			for (int32 Num = AutoCompleteElements.Num(), i = Num - 1; i >= 0; --i)
			{
				DrawElement(*AutoCompleteElements[i], i, Num);
			}
		}
		else
		{
			for (int32 Num = AutoCompleteElements.Num(), i = 0; i < Num; ++i)
			{
				DrawElement(*AutoCompleteElements[i], i, Num);
			}
		}
	}

	// determine the cursor position
	const FString TypedInputTextUpToCursor = FString::Printf(TEXT("%s%s"), *EnhancedConsolePrivate::ConsoleDefs::LeadingInputText, *TypedStr.Left(TypedStrPos));
	Canvas->StrLen(Font, TypedInputTextUpToCursor, xl, yl, bDPIAwareStringMeasurement);
	xl *= TextScale / DPIScale;
	yl *= TextScale / DPIScale;
	// draw the cursor
	ConsoleText.SetColor(EnhancedConsolePrivate::ConsoleDefs::CursorColor);
	ConsoleText.Text = FText::FromString(FString("_"));
	Canvas->DrawItem(ConsoleText, UserInputLinePos.X + InputTextOffset + xl, UserInputLinePos.Y - 1.0f - yl);

#if !UE_BUILD_SHIPPING
	if (IsEnhancedConsoleEnabled() && !CommandInputError.IsEmpty())
	{
		const int32 VisibleRows = FMath::Min(AutoComplete.Num(), static_cast<int32>(EnhancedConsolePrivate::MAX_AUTOCOMPLETION_LINES)) + (AutoComplete.Num() > EnhancedConsolePrivate::MAX_AUTOCOMPLETION_LINES ? 1 : 0);
		const float ToastTop = FMath::Max(0.0f, UserInputLinePos.Y - (VisibleRows + 2) * yl - EnhancedConsolePrivate::ConsoleDefs::AutocompleteGap * 3);
		const FString ErrorText = UE::ConsoleCompletion::FitText(Canvas, Font, CommandInputError, FMath::Max(0.0f, ClipX - UserInputLinePos.X - EnhancedConsolePrivate::ConsoleDefs::AutocompleteGap * 2) * DPIScale, bDPIAwareStringMeasurement, TextScale);
		float ErrorWidth = 0.0f;
		float ErrorHeight = 0.0f;
		Canvas->StrLen(Font, ErrorText, ErrorWidth, ErrorHeight, bDPIAwareStringMeasurement);
		const FVector2D ToastPosition(UserInputLinePos.X + EnhancedConsolePrivate::ConsoleDefs::AutocompleteGap, ToastTop);
		const FVector2D ToastSize(ErrorWidth * TextScale / DPIScale + EnhancedConsolePrivate::ConsoleDefs::AutocompleteGap, yl + EnhancedConsolePrivate::ConsoleDefs::AutocompleteGap);
		FCanvasTileItem Toast(ToastPosition, DefaultTexture_Black->GetResource(), ToastSize, BackgroundColor);
		Toast.BlendMode = SE_BLEND_AlphaBlend;
		Canvas->DrawItem(Toast);
		FCanvasBoxItem ToastBorder(ToastPosition, ToastSize);
		ToastBorder.SetColor(FLinearColor::Red);
		Canvas->DrawItem(ToastBorder);
		FCanvasTextItem ErrorItem(ToastPosition + FVector2D(EnhancedConsolePrivate::ConsoleDefs::AutocompleteGap / 2.0f, EnhancedConsolePrivate::ConsoleDefs::AutocompleteGap / 2.0f), FText::FromString(ErrorText), Font, FLinearColor::Red);
		ErrorItem.Scale = FVector2D(TextScale, TextScale);
		ErrorItem.EnableShadow(FLinearColor::Black);
		Canvas->DrawItem(ErrorItem);
	}
#endif

}

bool UEnhancedConsole::CanEarlyOutOnSearchNarrowing() const
{
	if (!IsEnhancedConsoleEnabled())
	{
		return true;
	}

	// Dropping the Cheat prefix can widen the match set, so narrowing is only safe while the stripped search still has text.
	return !GetAutoCompleteSearchText(TypedStr).IsEmpty();
}

bool UEnhancedConsole::TryPopulateArgumentSuggestions()
{
#if UE_BUILD_SHIPPING
	return false;
#else
	if (!IsEnhancedConsoleEnabled())
	{
		return false;
	}

	const FString SearchInput = GetAutoCompleteSearchText(TypedStr);

	// A match needs whitespace after the command name, so input without any cannot resolve an argument command.
	if (!FCString::Strchr(*SearchInput, TEXT(' ')))
	{
		return false;
	}

	FString ArgumentCommandName;

	for (const FAutoCompleteCommand& Candidate : AutoCompleteList)
	{
		const FString& Name = Candidate.SearchCommand.IsEmpty() ? Candidate.Command : Candidate.SearchCommand;
		if (!Candidate.ParameterHints.IsEmpty() && SearchInput.Len() > Name.Len() && Name.Len() > ArgumentCommandName.Len() && UE::ConsoleCompletion::StartsWithCommand(SearchInput, Name))
		{
			ArgumentCommandName = Name;
		}
	}

	if (!ArgumentCommandName.IsEmpty())
	{
		const bool bHasNamedSubcommands = AutoCompleteList.ContainsByPredicate([&ArgumentCommandName](const FAutoCompleteCommand& Candidate)
		{
			return Candidate.SearchCommand.Len() > ArgumentCommandName.Len() && UE::ConsoleCompletion::StartsWithCommand(Candidate.SearchCommand, ArgumentCommandName);
		});

		if (bHasNamedSubcommands)
		{
			ArgumentCommandName.Reset();
		}
	}

	if (ArgumentCommandName.IsEmpty())
	{
		return false;
	}

	for (const FAutoCompleteCommand& Candidate : AutoCompleteList)
	{
		if (Candidate.SearchCommand.Equals(ArgumentCommandName, ESearchCase::IgnoreCase))
		{
			const int32 Index = AutoComplete.Add(Candidate);
			if (Candidate.GetExecutionPrefix().Equals(InputExecutionPrefix, ESearchCase::CaseSensitive))
			{
				AutoCompleteCursor = Index;
			}
		}
	}

	return true;
#endif
}

void UEnhancedConsole::SortAutoComplete()
{
#if UE_BUILD_SHIPPING
	SortAutoCompleteLegacy();
#else
	if (!IsEnhancedConsoleEnabled())
	{
		SortAutoCompleteLegacy();
		return;
	}

	const FString SortInput = GetAutoCompleteSearchText(TypedStr);
	AutoComplete.Sort([SearchText = FStringView(SortInput), ExecutionPrefix = FStringView(InputExecutionPrefix)](const FAutoCompleteCommand& A, const FAutoCompleteCommand& B)
	{
		const FStringView AName = A.SearchCommand.IsEmpty() ? FStringView(A.Command) : FStringView(A.SearchCommand);
		const FStringView BName = B.SearchCommand.IsEmpty() ? FStringView(B.Command) : FStringView(B.SearchCommand);
		const bool bExactA = AName.Equals(SearchText, ESearchCase::IgnoreCase);
		const bool bExactB = BName.Equals(SearchText, ESearchCase::IgnoreCase);
		if (bExactA != bExactB)
		{
			return bExactA;
		}

		const bool bPrefixA = AName.StartsWith(SearchText, ESearchCase::IgnoreCase);
		const bool bPrefixB = BName.StartsWith(SearchText, ESearchCase::IgnoreCase);
		if (bPrefixA != bPrefixB)
		{
			return bPrefixA;
		}

		const int32 NameComparison = AName.Compare(BName, ESearchCase::IgnoreCase);
		if (NameComparison != 0)
		{
			return NameComparison < 0;
		}

		const bool bPreferredTargetA = A.GetExecutionPrefix().Equals(ExecutionPrefix, ESearchCase::IgnoreCase);
		const bool bPreferredTargetB = B.GetExecutionPrefix().Equals(ExecutionPrefix, ESearchCase::IgnoreCase);
		if (bPreferredTargetA != bPreferredTargetB)
		{
			return bPreferredTargetA;
		}

		return A < B;
	});
#endif
}

void UEnhancedConsole::SortAutoCompleteLegacy()
{
	AutoComplete.Sort([this](const FAutoCompleteCommand& A, const FAutoCompleteCommand& B)
		{
			// Give preference to commands that actually begin with what the user's typed so far
			if (A.Command.StartsWith(TypedStr))
			{
				if (!B.Command.StartsWith(TypedStr))
				{
					return true;
				}
			}
			else
			{
				if (B.Command.StartsWith(TypedStr))
				{
					return false;
				}
			}

			return A < B;
		});
}
