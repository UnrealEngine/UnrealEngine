// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Install/UnrealCanvasChildProcess.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Internationalization/Internationalization.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#define LOCTEXT_NAMESPACE "UnrealCanvasInstall"

// Same category name and "[UnrealCanvasInstall]" line prefix as UnrealCanvasInstaller.cpp,
// so one log filter covers both. Declared in UnrealCanvasChildProcess.h and defined
// here once, because UnrealCanvasInstaller.cpp logs to it too and a per-file
// DEFINE_LOG_CATEGORY_STATIC in both collides under a unity build.
DEFINE_LOG_CATEGORY(LogUnrealCanvasInstall);

namespace UE::UnrealCanvasBridge
{
	namespace InstallEventParsing
	{
		/** An id or key as C2 allows it: [A-Za-z0-9._-]+. Also keeps it safe to show and to log. */
		static bool IsValidItemId(FStringView Id)
		{
			if (Id.IsEmpty())
			{
				return false;
			}
			for (const TCHAR Char : Id)
			{
				const bool bAllowed = (Char >= TEXT('A') && Char <= TEXT('Z'))
					|| (Char >= TEXT('a') && Char <= TEXT('z'))
					|| (Char >= TEXT('0') && Char <= TEXT('9'))
					|| Char == TEXT('.') || Char == TEXT('_') || Char == TEXT('-');
				if (!bAllowed)
				{
					return false;
				}
			}
			return true;
		}

		/** A non-negative decimal count, as "bytes" carries them. Rejects signs, spaces and overflow. */
		static bool TryParseByteCount(FStringView Token, int64& OutValue)
		{
			if (Token.IsEmpty() || Token.Len() > 18)
			{
				// 18 digits stay below INT64_MAX, and no download is an exabyte.
				return false;
			}
			int64 Value = 0;
			for (const TCHAR Char : Token)
			{
				if (Char < TEXT('0') || Char > TEXT('9'))
				{
					return false;
				}
				Value = Value * 10 + (Char - TEXT('0'));
			}
			OutValue = Value;
			return true;
		}

		/** Split off the next space-separated token. Rest is empty when there is none. */
		static FStringView NextToken(FStringView Text, FStringView& OutRest)
		{
			int32 SpaceIndex = INDEX_NONE;
			if (Text.FindChar(TEXT(' '), SpaceIndex))
			{
				OutRest = Text.RightChop(SpaceIndex + 1);
				return Text.Left(SpaceIndex);
			}
			OutRest = FStringView();
			return Text;
		}

		static EUnrealCanvasInstallLineKind Ignore(const FString& Line, const TCHAR* Why)
		{
			UE_LOGF(LogUnrealCanvasInstall, Verbose, "[UnrealCanvasInstall] Ignoring install event (%ls): %ls", Why, *Line);
			return EUnrealCanvasInstallLineKind::Ignored;
		}

		static EUnrealCanvasInstallLineKind ParsePlan(const FString& Line, FStringView Json, FUnrealCanvasInstallEvent& OutEvent)
		{
			TSharedPtr<FJsonObject> Root;
			const TSharedRef<TJsonReader<TCHAR>> Reader = TJsonReaderFactory<TCHAR>::Create(FString(Json));
			if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
			{
				return Ignore(Line, TEXT("plan is not a JSON object"));
			}

			int32 Version = 0;
			if (!Root->TryGetNumberField(TEXTVIEW("v"), Version) || Version != UE::UnrealCanvas::ExternalNames::InstallPlanVersion)
			{
				// A higher "v" is a breaking change this build cannot read, so no checklist beats a wrong one.
				return Ignore(Line, TEXT("unsupported plan version"));
			}

			const TArray<TSharedPtr<FJsonValue>>* JsonItems = nullptr;
			if (!Root->TryGetArrayField(TEXTVIEW("items"), JsonItems) || !JsonItems)
			{
				return Ignore(Line, TEXT("plan has no items array"));
			}

			TArray<FUnrealCanvasInstallPlanItem> PlanItems;
			PlanItems.Reserve(JsonItems->Num());
			for (const TSharedPtr<FJsonValue>& JsonItem : *JsonItems)
			{
				const TSharedPtr<FJsonObject>* ItemObject = nullptr;
				if (!JsonItem.IsValid() || !JsonItem->TryGetObject(ItemObject) || !ItemObject || !ItemObject->IsValid())
				{
					return Ignore(Line, TEXT("plan item is not an object"));
				}

				FUnrealCanvasInstallPlanItem Item;
				if (!(*ItemObject)->TryGetStringField(TEXTVIEW("id"), Item.Id) || !IsValidItemId(Item.Id))
				{
					return Ignore(Line, TEXT("plan item has no valid id"));
				}
				if (PlanItems.ContainsByPredicate([&Item](const FUnrealCanvasInstallPlanItem& Other) { return Other.Id == Item.Id; }))
				{
					return Ignore(Line, TEXT("plan names an item twice"));
				}

				// C3 fixes ns to the String Table id and key to the item id, so a plan that leaves
				// them out means the same thing.
				if (!(*ItemObject)->TryGetStringField(TEXTVIEW("ns"), Item.Namespace) || Item.Namespace.IsEmpty())
				{
					Item.Namespace = UE::UnrealCanvas::ExternalNames::InstallerStringTableId;
				}
				if (!(*ItemObject)->TryGetStringField(TEXTVIEW("key"), Item.Key) || Item.Key.IsEmpty())
				{
					Item.Key = Item.Id;
				}
				if (!(*ItemObject)->TryGetStringField(TEXTVIEW("label"), Item.Label) || Item.Label.TrimStartAndEnd().IsEmpty())
				{
					Item.Label = Item.Id;
				}
				int64 Bytes = 0;
				Item.Bytes = (*ItemObject)->TryGetNumberField(TEXTVIEW("bytes"), Bytes) ? FMath::Max<int64>(0, Bytes) : 0;

				PlanItems.Add(MoveTemp(Item));
			}

			OutEvent = FUnrealCanvasInstallEvent();
			OutEvent.Type = EUnrealCanvasInstallEventType::Plan;
			OutEvent.PlanItems = MoveTemp(PlanItems);
			return EUnrealCanvasInstallLineKind::Event;
		}

		static EUnrealCanvasInstallLineKind ParseItem(const FString& Line, FStringView Args, FUnrealCanvasInstallEvent& OutEvent)
		{
			using namespace UE::UnrealCanvas::ExternalNames;

			FStringView Rest;
			const FStringView Id = NextToken(Args, Rest);
			if (!IsValidItemId(Id))
			{
				return Ignore(Line, TEXT("item id is missing or invalid"));
			}

			FStringView EventArgs;
			const FStringView EventName = NextToken(Rest, EventArgs);

			FUnrealCanvasInstallEvent Event;
			Event.ItemId = FString(Id);
			if (EventName.Equals(InstallItemStartEvent, ESearchCase::CaseSensitive))
			{
				Event.Type = EUnrealCanvasInstallEventType::ItemStart;
			}
			else if (EventName.Equals(InstallItemBytesEvent, ESearchCase::CaseSensitive))
			{
				FStringView TotalArgs;
				const FStringView DoneToken = NextToken(EventArgs, TotalArgs);
				FStringView Unused;
				const FStringView TotalToken = NextToken(TotalArgs, Unused);
				if (!TryParseByteCount(DoneToken, Event.BytesDone) || !TryParseByteCount(TotalToken, Event.BytesTotal))
				{
					return Ignore(Line, TEXT("bytes needs two counts"));
				}
				Event.Type = EUnrealCanvasInstallEventType::ItemBytes;
			}
			else if (EventName.Equals(InstallItemDoneEvent, ESearchCase::CaseSensitive))
			{
				Event.Type = EUnrealCanvasInstallEventType::ItemDone;
			}
			else if (EventName.Equals(InstallItemSkippedEvent, ESearchCase::CaseSensitive))
			{
				Event.Type = EUnrealCanvasInstallEventType::ItemSkipped;
			}
			else if (EventName.Equals(InstallItemFailedEvent, ESearchCase::CaseSensitive))
			{
				Event.Type = EUnrealCanvasInstallEventType::ItemFailed;
				Event.Message = FString(EventArgs).TrimStartAndEnd();
			}
			else
			{
				return Ignore(Line, EventName.IsEmpty() ? TEXT("item has no event") : TEXT("unknown item event"));
			}

			OutEvent = MoveTemp(Event);
			return EUnrealCanvasInstallLineKind::Event;
		}
	}

	EUnrealCanvasInstallLineKind TryParseInstallEvent(const FString& Line, FUnrealCanvasInstallEvent& OutEvent)
	{
		using namespace UE::UnrealCanvas::ExternalNames;

		FStringView Body;
		for (const TCHAR* Tag : { InstallProgressTag, LegacyInstallProgressTag })
		{
			const FStringView TagView(Tag);
			if (Line.StartsWith(TagView, ESearchCase::CaseSensitive)
				&& Line.Len() > TagView.Len() && Line[TagView.Len()] == TEXT(' '))
			{
				Body = FStringView(Line).RightChop(TagView.Len() + 1);
				break;
			}
		}
		if (Body.IsEmpty())
		{
			// Untagged, or a bare tag. A bare tag carries no verb, so it is no event either.
			return Line.StartsWith(InstallProgressTag, ESearchCase::CaseSensitive)
				|| Line.StartsWith(LegacyInstallProgressTag, ESearchCase::CaseSensitive)
				? InstallEventParsing::Ignore(Line, TEXT("no verb"))
				: EUnrealCanvasInstallLineKind::NotEvent;
		}

		FStringView Args;
		const FStringView Verb = InstallEventParsing::NextToken(Body, Args);
		if (Verb.Equals(TEXTVIEW("progress"), ESearchCase::CaseSensitive))
		{
			// TryGetProgressRemainder's, unchanged.
			return EUnrealCanvasInstallLineKind::NotEvent;
		}
		if (Verb.Equals(InstallPlanVerb, ESearchCase::CaseSensitive))
		{
			return InstallEventParsing::ParsePlan(Line, Args, OutEvent);
		}
		if (Verb.Equals(InstallItemVerb, ESearchCase::CaseSensitive))
		{
			return InstallEventParsing::ParseItem(Line, Args, OutEvent);
		}
		return InstallEventParsing::Ignore(Line, TEXT("unknown verb"));
	}

	FUnrealCanvasChildProcess::~FUnrealCanvasChildProcess()
	{
		if (ProcessHandle.IsValid())
		{
			FPlatformProcess::TerminateProc(ProcessHandle);
			FPlatformProcess::CloseProc(ProcessHandle);
		}
		ClosePipes();
	}

	bool FUnrealCanvasChildProcess::Launch(const FString& Exe, const FString& Args)
	{
		if (IsRunning())
		{
			return false;
		}

		if (!FPlatformProcess::CreatePipe(ReadPipe, WritePipe))
		{
			// Without this, CreateProc would still launch the child with a null
			// WritePipe: it would run to completion invisibly, since DrainOutput
			// no-ops on a null ReadPipe -- no progress, and no output on the
			// eventual failure card.
			// CreatePipe can fail *after* opening both handles (its
			// SetHandleInformation step), so close before nulling. ClosePipe
			// null-checks each handle, so this is safe when nothing was opened.
			ClosePipes();
			return false;
		}

		ProcessHandle = FPlatformProcess::CreateProc(
			*Exe, *Args, /*bLaunchDetached=*/false, /*bLaunchHidden=*/true,
			/*bLaunchReallyHidden=*/true, nullptr, 0, nullptr, WritePipe);

		if (!ProcessHandle.IsValid())
		{
			ClosePipes();
			return false;
		}

		return true;
	}

	void FUnrealCanvasChildProcess::AppendOutput(const FString& Chunk)
	{
		PendingOutput += Chunk;

		int32 NewlineIndex = INDEX_NONE;
		while (PendingOutput.FindChar(TEXT('\n'), NewlineIndex))
		{
			FString Line = PendingOutput.Left(NewlineIndex);
			PendingOutput.RightChopInline(NewlineIndex + 1, EAllowShrinking::No);
			Line.TrimEndInline();

			FString Remainder;
			if (TryGetProgressRemainder(Line, Remainder))
			{
				// "<InstallProgressTag> progress 42 Extracting"
				FString PercentToken;
				FString Message;
				if (!Remainder.Split(TEXT(" "), &PercentToken, &Message))
				{
					PercentToken = Remainder;
				}
				Progress = FMath::Clamp(FCString::Atoi(*PercentToken) / 100.0f, 0.0f, 1.0f);
				ProgressMessage = Message.IsEmpty()
					? LOCTEXT("Working", "Installing")
					: FText::FromString(Message);
				ProgressLineDelegate.ExecuteIfBound(Progress, Message);
				continue;
			}

			FUnrealCanvasInstallEvent Event;
			const EUnrealCanvasInstallLineKind Kind = TryParseInstallEvent(Line, Event);
			if (Kind == EUnrealCanvasInstallLineKind::Event)
			{
				Checklist.ApplyEvent(Event);
				InstallEventDelegate.ExecuteIfBound(Event);
			}
			else if (Kind == EUnrealCanvasInstallLineKind::NotEvent && !Line.IsEmpty())
			{
				OutputLineDelegate.ExecuteIfBound(Line);
				OutputTail += Line + TEXT("\n");
				if (OutputTail.Len() > OutputTailLimit)
				{
					OutputTail.RightChopInline(OutputTail.Len() - OutputTailLimit, EAllowShrinking::No);
				}
				UE_LOGF(LogUnrealCanvasInstall, Log, "[UnrealCanvasInstall] %ls", *Line);
			}
		}
	}

	void FUnrealCanvasChildProcess::DrainOutput()
	{
		if (!ReadPipe)
		{
			return;
		}
		AppendOutput(FPlatformProcess::ReadPipe(ReadPipe));
	}

	bool FUnrealCanvasChildProcess::PollForExit(int32& OutExitCode)
	{
		if (!ProcessHandle.IsValid())
		{
			return false;
		}

		DrainOutput();

		if (FPlatformProcess::IsProcRunning(ProcessHandle))
		{
			return false;
		}

		int32 ReturnCode = -1;
		FPlatformProcess::GetProcReturnCode(ProcessHandle, &ReturnCode);
		FPlatformProcess::CloseProc(ProcessHandle);
		ProcessHandle.Reset();

		// The child can write its last lines and exit between the drain above and
		// the running test, so drain once more before the pipe goes away.
		DrainOutput();
		// A final error need not end in a newline. Deliver it before reporting exit.
		if (!PendingOutput.IsEmpty())
		{
			AppendOutput(TEXT("\n"));
		}
		ClosePipes();
		Checklist.MarkRunEnded(ReturnCode == 0);

		OutExitCode = ReturnCode;
		return true;
	}

	void FUnrealCanvasChildProcess::Reset()
	{
		if (IsRunning())
		{
			return;
		}

		PendingOutput.Empty();
		OutputTail.Empty();
		Progress = 0.0f;
		ProgressMessage = FText::GetEmpty();
		Checklist.Reset();
	}

	void FUnrealCanvasChildProcess::ClosePipes()
	{
		if (ReadPipe || WritePipe)
		{
			FPlatformProcess::ClosePipe(ReadPipe, WritePipe);
			ReadPipe = nullptr;
			WritePipe = nullptr;
		}
	}
}

#undef LOCTEXT_NAMESPACE
