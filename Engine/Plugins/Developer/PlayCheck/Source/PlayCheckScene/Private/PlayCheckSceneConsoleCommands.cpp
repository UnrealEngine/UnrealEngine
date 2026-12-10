// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Misc/OutputDeviceNull.h"
#include "PlayCheckSceneCompare.h"
#include "PlayCheckSceneParsing.h"
#include "PlayCheckSceneRecorder.h"
#include "PlayCheckSceneSnapshot.h"
#include "PlayCheckSceneTrace.h"
#include "UObject/UnrealType.h"

// Console access for builds with no editor scripting: cooked clients and dedicated servers. Arguments are the fields
// of FPlayCheckSceneQuery and FPlayCheckSceneRecordOptions, found by reflection, so a new field reaches the console
// without a change here. Each file is written under Saved/PlayCheck/Scene/ and its path logged after a fixed tag.
namespace UE::PlayCheckScene
{
namespace
{
	// The tag a harness greps for; the full file path follows it.
	constexpr const TCHAR* SnapshotFileTag = TEXT("[PlayCheckScene] snapshot_file=");
	constexpr const TCHAR* TraceFileTag = TEXT("[PlayCheckScene] trace_file=");
	constexpr const TCHAR* CompareFileTag = TEXT("[PlayCheckScene] compare_file=");

	TArray<FString> SplitList(const FString& Value)
	{
		TArray<FString> Items;
		Value.ParseIntoArray(Items, TEXT(","));
		for (FString& Item : Items)
		{
			Item.TrimStartAndEndInline();
		}
		Items.RemoveAll([](const FString& Item) { return Item.IsEmpty(); });
		return Items;
	}

	// A class by path (/Script/Engine.StaticMeshActor, /Game/BP_Crate.BP_Crate_C) or short name (StaticMeshActor, BP_Crate).
	UClass* FindActorClass(const FString& Name)
	{
		UClass* Class = Name.Contains(TEXT("/")) ? LoadObject<UClass>(nullptr, *Name) : UClass::TryFindTypeSlow<UClass>(Name);
		if (Class == nullptr && !Name.Contains(TEXT("/")))
		{
			Class = UClass::TryFindTypeSlow<UClass>(Name + TEXT("_C"));
		}
		return Class != nullptr && Class->IsChildOf<AActor>() ? Class : nullptr;
	}

	FProperty* FindField(const UScriptStruct& Struct, const FString& Key)
	{
		for (TFieldIterator<FProperty> It(&Struct); It; ++It)
		{
			const FString Name = It->GetName();
			// Bools may be named with or without their b prefix.
			if (Name.Equals(Key, ESearchCase::IgnoreCase) || (CastField<FBoolProperty>(*It) != nullptr && Name.Mid(1).Equals(Key, ESearchCase::IgnoreCase)))
			{
				return *It;
			}
		}
		return nullptr;
	}

	FString FieldNames(const UScriptStruct& Struct)
	{
		TArray<FString> Names;
		for (TFieldIterator<FProperty> It(&Struct); It; ++It)
		{
			Names.Add(It->GetName());
		}
		return FString::Join(Names, TEXT(", "));
	}

	// Sets one field from console text, strictly: numbers and flags must parse whole, and classes must exist.
	bool SetField(const FProperty& Property, void* const Container, const FString& Value, FString& OutError)
	{
		void* const Field = Property.ContainerPtrToValuePtr<void>(Container);
		if (const FBoolProperty* const Bool = CastField<FBoolProperty>(&Property))
		{
			bool bValue = false;
			if (!ParseFlag(Value, bValue))
			{
				OutError = TEXT("takes 0, 1, true or false");
				return false;
			}
			Bool->SetPropertyValue(Field, bValue);
			return true;
		}
		if (const FIntProperty* const Int = CastField<FIntProperty>(&Property))
		{
			int32 IntValue = 0;
			if (!ParseWholeNumber(Value, IntValue))
			{
				OutError = TEXT("takes a whole number");
				return false;
			}
			Int->SetPropertyValue(Field, IntValue);
			return true;
		}
		if (const FNumericProperty* const Number = CastField<FNumericProperty>(&Property); Number != nullptr && Number->IsFloatingPoint())
		{
			double NumberValue = 0.0;
			if (!ParseFiniteNumber(Value, NumberValue))
			{
				OutError = TEXT("takes a finite number");
				return false;
			}
			// A float field would store a larger double as infinity.
			if (CastField<FFloatProperty>(Number) != nullptr && FMath::Abs(NumberValue) > TNumericLimits<float>::Max())
			{
				OutError = TEXT("takes a number within float range");
				return false;
			}
			Number->SetFloatingPointPropertyValue(Field, NumberValue);
			return true;
		}
		if (const FArrayProperty* const Array = CastField<FArrayProperty>(&Property))
		{
			FScriptArrayHelper Helper(Array, Field);
			Helper.EmptyValues();
			for (const FString& Item : SplitList(Value))
			{
				const int32 Index = Helper.AddValue();
				if (const FClassProperty* const ClassInner = CastField<FClassProperty>(Array->Inner))
				{
					UClass* const Class = FindActorClass(Item);
					if (Class == nullptr)
					{
						OutError = FString::Printf(TEXT("has no actor class '%s'"), *Item);
						return false;
					}
					ClassInner->SetObjectPropertyValue(Helper.GetRawPtr(Index), Class);
				}
				else if (FOutputDeviceNull Errors; Array->Inner->ImportText_Direct(*Item, Helper.GetRawPtr(Index), nullptr, PPF_None, &Errors) == nullptr)
				{
					OutError = FString::Printf(TEXT("cannot read '%s'"), *Item);
					return false;
				}
			}
			return true;
		}
		FOutputDeviceNull Errors;
		if (Property.ImportText_Direct(*Value, Field, nullptr, PPF_None, &Errors) == nullptr)
		{
			OutError = TEXT("cannot read the value");
			return false;
		}
		return true;
	}

	// Applies key=value arguments to a struct; keys in Extras are returned instead. Logs and fails on a bad argument.
	bool ApplyArgs(const TCHAR* Verb, const UScriptStruct& Struct, void* const Value, const TArray<FString>& Args, const TArray<FString>& Extras, TMap<FString, FString>& OutExtras)
	{
		for (const FString& Arg : Args)
		{
			FString Key;
			FString Text;
			if (!Arg.Split(TEXT("="), &Key, &Text))
			{
				UE_LOGF(LogPlayCheckScene, Error, "%ls: '%ls' is not key=value; see 'help %ls'", Verb, *Arg, Verb);
				return false;
			}
			// The console keeps the quotes of Key="a value" (only a token that starts with a quote loses them).
			if (Text.Len() >= 2 && Text.StartsWith(TEXT("\"")) && Text.EndsWith(TEXT("\"")))
			{
				Text.MidInline(1, Text.Len() - 2);
			}
			if (Extras.ContainsByPredicate([&Key](const FString& Extra) { return Extra.Equals(Key, ESearchCase::IgnoreCase); }))
			{
				OutExtras.Add(Key.ToLower(), Text);
				continue;
			}
			const FProperty* const Property = FindField(Struct, Key);
			if (Property == nullptr)
			{
				UE_LOGF(LogPlayCheckScene, Error, "%ls: unknown key '%ls'; keys are %ls, %ls", Verb, *Key, *FieldNames(Struct), *FString::Join(Extras, TEXT(", ")));
				return false;
			}
			FString Error;
			if (!SetField(*Property, Value, Text, Error))
			{
				UE_LOGF(LogPlayCheckScene, Error, "%ls: %ls %ls (got '%ls')", Verb, *Property->GetName(), *Error, *Text);
				return false;
			}
		}
		return true;
	}

	// The world a command acts on: world=<spec> if given, else the world the console runs in.
	UWorld* FindWorld(const TCHAR* Verb, const TMap<FString, FString>& Extras, UWorld* HandedWorld)
	{
		const FString* const Spec = Extras.Find(TEXT("world"));
		if (Spec == nullptr && HandedWorld != nullptr)
		{
			return HandedWorld;
		}
		TValueOrError<UWorld*, FString> Resolved = ResolveWorld(Spec != nullptr ? *Spec : FString());
		if (Resolved.HasError())
		{
			UE_LOGF(LogPlayCheckScene, Error, "%ls: %ls", Verb, *Resolved.GetError());
			return nullptr;
		}
		return Resolved.GetValue();
	}

	UPlayCheckSceneRecorder* FindRecorder(const TCHAR* Verb, const TMap<FString, FString>& Extras, UWorld* HandedWorld)
	{
		UWorld* const World = FindWorld(Verb, Extras, HandedWorld);
		UPlayCheckSceneRecorder* const Recorder = World != nullptr ? World->GetSubsystem<UPlayCheckSceneRecorder>() : nullptr;
		if (World != nullptr && Recorder == nullptr)
		{
			UE_LOGF(LogPlayCheckScene, Error, "%ls: world '%ls' cannot record (only PIE and game worlds can)", Verb, *World->GetName());
		}
		return Recorder;
	}

	void OnSnapshotCommand(const TArray<FString>& Args, UWorld* HandedWorld)
	{
		FPlayCheckSceneQuery Query;
		TMap<FString, FString> Extras;
		if (!ApplyArgs(TEXT("scene.snapshot"), *FPlayCheckSceneQuery::StaticStruct(), &Query, Args, { TEXT("world"), TEXT("log") }, Extras))
		{
			return;
		}
		bool bLog = false;
		if (const FString* const Log = Extras.Find(TEXT("log")); Log != nullptr && !ParseFlag(*Log, bLog))
		{
			UE_LOGF(LogPlayCheckScene, Error, "scene.snapshot: log takes 0, 1, true or false");
			return;
		}
		UWorld* const World = FindWorld(TEXT("scene.snapshot"), Extras, HandedWorld);
		if (World == nullptr)
		{
			return;
		}
		TValueOrError<FPlayCheckSceneSnapshot, FString> Snapshot = TakeSnapshot(*World, Query);
		if (Snapshot.HasError())
		{
			UE_LOGF(LogPlayCheckScene, Error, "scene.snapshot: %ls", *Snapshot.GetError());
			return;
		}
		const FString Text = ToJson(Snapshot.GetValue());
		TValueOrError<FString, FString> Path = WriteSceneFile(SnapshotFileBaseName(*World), Text);
		if (Path.HasError())
		{
			UE_LOGF(LogPlayCheckScene, Error, "scene.snapshot: %ls", *Path.GetError());
			return;
		}
		UE_LOGF(LogPlayCheckScene, Display, "%ls%ls", SnapshotFileTag, *Path.GetValue());
		if (bLog)
		{
			UE_LOGF(LogPlayCheckScene, Display, "%ls", *Text);
		}
	}

	// scene.trace, scene.sight, scene.ground and scene.overlap: a query struct from key=value arguments, run on the world,
	// written as JSON with its path logged after TraceFileTag.
	template <typename QueryType, typename ResultType>
	void RunTraceCommand(const TCHAR* Verb, const TCHAR* FileSuffix, const TArray<FString>& Args, UWorld* HandedWorld,
		TValueOrError<ResultType, FString> (*Run)(UWorld&, const QueryType&))
	{
		QueryType Query;
		TMap<FString, FString> Extras;
		if (!ApplyArgs(Verb, *QueryType::StaticStruct(), &Query, Args, { TEXT("world"), TEXT("log") }, Extras))
		{
			return;
		}
		bool bLog = false;
		if (const FString* const Log = Extras.Find(TEXT("log")); Log != nullptr && !ParseFlag(*Log, bLog))
		{
			UE_LOGF(LogPlayCheckScene, Error, "%ls: log takes 0, 1, true or false", Verb);
			return;
		}
		UWorld* const World = FindWorld(Verb, Extras, HandedWorld);
		if (World == nullptr)
		{
			return;
		}
		TValueOrError<ResultType, FString> Result = Run(*World, Query);
		if (Result.HasError())
		{
			UE_LOGF(LogPlayCheckScene, Error, "%ls: %ls", Verb, *Result.GetError());
			return;
		}
		const FString Text = ToJson(Result.GetValue());
		TValueOrError<FString, FString> Path = WriteSceneFile(SnapshotFileBaseName(*World) + FileSuffix, Text);
		if (Path.HasError())
		{
			UE_LOGF(LogPlayCheckScene, Error, "%ls: %ls", Verb, *Path.GetError());
			return;
		}
		UE_LOGF(LogPlayCheckScene, Display, "%ls%ls", TraceFileTag, *Path.GetValue());
		if (bLog)
		{
			UE_LOGF(LogPlayCheckScene, Display, "%ls", *Text);
		}
	}

	void OnTraceCommand(const TArray<FString>& Args, UWorld* HandedWorld)
	{
		RunTraceCommand(TEXT("scene.trace"), TEXT("_trace"), Args, HandedWorld, &TraceScene);
	}

	void OnSightCommand(const TArray<FString>& Args, UWorld* HandedWorld)
	{
		RunTraceCommand(TEXT("scene.sight"), TEXT("_sight"), Args, HandedWorld, &CheckLineOfSight);
	}

	void OnGroundCommand(const TArray<FString>& Args, UWorld* HandedWorld)
	{
		RunTraceCommand(TEXT("scene.ground"), TEXT("_ground"), Args, HandedWorld, &ProbeGround);
	}

	void OnOverlapCommand(const TArray<FString>& Args, UWorld* HandedWorld)
	{
		RunTraceCommand(TEXT("scene.overlap"), TEXT("_overlap"), Args, HandedWorld, &OverlapScene);
	}

	// Spans worlds, so it takes no world= key: the query's Worlds field picks them (every play world by default).
	void OnCompareCommand(const TArray<FString>& Args, UWorld* HandedWorld)
	{
		FPlayCheckSceneCompareQuery Query;
		TMap<FString, FString> Extras;
		if (!ApplyArgs(TEXT("scene.compare"), *FPlayCheckSceneCompareQuery::StaticStruct(), &Query, Args, { TEXT("log") }, Extras))
		{
			return;
		}
		bool bLog = false;
		if (const FString* const Log = Extras.Find(TEXT("log")); Log != nullptr && !ParseFlag(*Log, bLog))
		{
			UE_LOGF(LogPlayCheckScene, Error, "scene.compare: log takes 0, 1, true or false");
			return;
		}
		TValueOrError<FPlayCheckSceneComparison, FString> Result = CompareWorlds(Query);
		if (Result.HasError())
		{
			UE_LOGF(LogPlayCheckScene, Error, "scene.compare: %ls", *Result.GetError());
			return;
		}
		const FString Text = ToJson(Result.GetValue());
		// Numbered within the frame, so a second compare in one frame does not replace the first's file.
		static uint64 LastFrame = 0;
		static int32 InFrame = 0;
		InFrame = LastFrame == GFrameCounter ? InFrame + 1 : 0;
		LastFrame = GFrameCounter;
		const FString BaseName = InFrame == 0 ? FString::Printf(TEXT("compare_f%llu"), static_cast<uint64>(GFrameCounter))
			: FString::Printf(TEXT("compare_f%llu_%d"), static_cast<uint64>(GFrameCounter), InFrame + 1);
		TValueOrError<FString, FString> Path = WriteSceneFile(BaseName, Text);
		if (Path.HasError())
		{
			UE_LOGF(LogPlayCheckScene, Error, "scene.compare: %ls", *Path.GetError());
			return;
		}
		UE_LOGF(LogPlayCheckScene, Display, "%ls%ls", CompareFileTag, *Path.GetValue());
		if (bLog)
		{
			UE_LOGF(LogPlayCheckScene, Display, "%ls", *Text);
		}
	}

	void OnCollectionCommand(const TArray<FString>& Args, UWorld* HandedWorld)
	{
		FPlayCheckSceneRecordOptions Unused;
		TMap<FString, FString> Extras;
		if (!ApplyArgs(TEXT("scene.collection"), *FPlayCheckSceneRecordOptions::StaticStruct(), &Unused, Args, { TEXT("world"), TEXT("collection") }, Extras))
		{
			return;
		}
		const FString* const Collection = Extras.Find(TEXT("collection"));
		if (Collection == nullptr)
		{
			UE_LOGF(LogPlayCheckScene, Error, "scene.collection: give collection=<asset path>");
			return;
		}
		if (UWorld* const World = FindWorld(TEXT("scene.collection"), Extras, HandedWorld))
		{
			TValueOrError<FPlayCheckSceneCollectionValues, FString> Values = ReadMaterialCollection(*World, *Collection);
			if (Values.HasError())
			{
				UE_LOGF(LogPlayCheckScene, Error, "scene.collection: %ls", *Values.GetError());
				return;
			}
			UE_LOGF(LogPlayCheckScene, Display, "scene.collection: %ls", *ToJson(Values.GetValue()));
		}
	}

	void OnWorldsCommand(const TArray<FString>& Args, UWorld* HandedWorld)
	{
		for (const FPlayCheckSceneWorldInfo& Info : DescribeWorlds())
		{
			UE_LOGF(LogPlayCheckScene, Display, "%ls", *ToJson(Info));
		}
	}

	void OnRecordStartCommand(const TArray<FString>& Args, UWorld* HandedWorld)
	{
		FPlayCheckSceneRecordOptions Options;
		TMap<FString, FString> Extras;
		if (!ApplyArgs(TEXT("scene.record.start"), *FPlayCheckSceneRecordOptions::StaticStruct(), &Options, Args, { TEXT("world") }, Extras))
		{
			return;
		}
		if (UPlayCheckSceneRecorder* const Recorder = FindRecorder(TEXT("scene.record.start"), Extras, HandedWorld))
		{
			TValueOrError<FPlayCheckSceneRecordingStatus, FString> Result = Recorder->StartRecording(Options);
			if (Result.HasError())
			{
				UE_LOGF(LogPlayCheckScene, Error, "scene.record.start: %ls", *Result.GetError());
			}
		}
	}

	void OnRecordStopCommand(const TArray<FString>& Args, UWorld* HandedWorld)
	{
		FPlayCheckSceneRecordOptions Unused;
		TMap<FString, FString> Extras;
		if (!ApplyArgs(TEXT("scene.record.stop"), *FPlayCheckSceneRecordOptions::StaticStruct(), &Unused, Args, { TEXT("world") }, Extras))
		{
			return;
		}
		if (UPlayCheckSceneRecorder* const Recorder = FindRecorder(TEXT("scene.record.stop"), Extras, HandedWorld))
		{
			TValueOrError<FPlayCheckSceneRecordingStatus, FString> Result = Recorder->StopRecording();
			UE_LOGF(LogPlayCheckScene, Display, "scene.record.stop: %ls", Result.HasError() ? *Result.GetError() : *ToJson(Result.GetValue()));
		}
	}

	void OnRecordStatusCommand(const TArray<FString>& Args, UWorld* HandedWorld)
	{
		FPlayCheckSceneRecordOptions Unused;
		TMap<FString, FString> Extras;
		if (!ApplyArgs(TEXT("scene.record.status"), *FPlayCheckSceneRecordOptions::StaticStruct(), &Unused, Args, { TEXT("world") }, Extras))
		{
			return;
		}
		if (UPlayCheckSceneRecorder* const Recorder = FindRecorder(TEXT("scene.record.status"), Extras, HandedWorld))
		{
			UE_LOGF(LogPlayCheckScene, Display, "%ls", *ToJson(Recorder->GetStatus()));
		}
	}

	FAutoConsoleCommandWithWorldAndArgs SnapshotCommand(
		TEXT("scene.snapshot"),
		TEXT("scene.snapshot [Key=Value ...] [world=<spec>] [log=0|1]\n")
		TEXT("Write a scene snapshot as JSON under <Project>/Saved/PlayCheck/Scene/ and log its path after '[PlayCheckScene] snapshot_file='. ")
		TEXT("Keys are FPlayCheckSceneQuery's fields: Detail=Summary|Standard|Full, Subject=player|player:N|camera|point:X,Y,Z[,Yaw]|none|<actor>, ")
		TEXT("Radius=<cm>, Classes=A,B, Tags=A,B, NamePattern=<substring or /regex/>, IncludeEnvironment=0|1, BearingFromView=0|1, MaxActors=N, Properties=Health,Comp.Value,Mesh.Materials[0].Tint, ")
		TEXT("IncludeEffects=0|1, EffectPattern=<substring or /regex/>. ")
		TEXT("world takes auto, editor, server, client, pie:N or a world name, and defaults to the world the console runs in. log=1 also logs the JSON."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&OnSnapshotCommand));

	// The trace commands share the snapshot's world= and log= keys; vectors take (X=..,Y=..,Z=..) and channels their
	// enum name (ECC_Visibility, ECC_Pawn, ECC_GameTraceChannel1).
	FAutoConsoleCommandWithWorldAndArgs TraceCommand(
		TEXT("scene.trace"),
		TEXT("scene.trace [Key=Value ...] [world=<spec>] [log=0|1]\n")
		TEXT("Trace a line or sphere and write what it hits as JSON under <Project>/Saved/PlayCheck/Scene/, logging its path after '[PlayCheckScene] trace_file='. ")
		TEXT("Keys are FPlayCheckSceneTraceQuery's fields: From=player|camera|point:X,Y,Z|<actor>, To=point:X,Y,Z|<actor> (empty: along Direction), ")
		TEXT("Direction=(X=1,Y=0,Z=0), Distance=<cm>, Radius=<cm, 0 for a line>, Channel=ECC_Visibility, AllHits=0|1, TraceComplex=0|1, MaxHits=N."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&OnTraceCommand));

	FAutoConsoleCommandWithWorldAndArgs SightCommand(
		TEXT("scene.sight"),
		TEXT("scene.sight [Key=Value ...] [world=<spec>] [log=0|1]\n")
		TEXT("Test line of sight from a point to every matching actor (rays to its bounds centre, top, bottom and sides), written as JSON like scene.trace. ")
		TEXT("Keys are FPlayCheckSceneSightQuery's fields: From, Classes=A,B, Tags=A,B, NamePattern, IncludeEnvironment, Radius, MaxTargets, Channel, TraceComplex."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&OnSightCommand));

	FAutoConsoleCommandWithWorldAndArgs GroundCommand(
		TEXT("scene.ground"),
		TEXT("scene.ground [Key=Value ...] [world=<spec>] [log=0|1]\n")
		TEXT("Probe the ground under a subject or every matching actor: height above it, slope, walkable, grounded; written as JSON like scene.trace. ")
		TEXT("Keys are FPlayCheckSceneGroundQuery's fields: Subject, Classes, Tags, NamePattern, MaxDepth, GroundedTolerance, Channel, MaxActors."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&OnGroundCommand));

	FAutoConsoleCommandWithWorldAndArgs OverlapCommand(
		TEXT("scene.overlap"),
		TEXT("scene.overlap [Key=Value ...] [world=<spec>] [log=0|1]\n")
		TEXT("List the actors inside a sphere, box or capsule, optionally with line of sight from its centre; written as JSON like scene.trace. ")
		TEXT("Keys are FPlayCheckSceneOverlapQuery's fields: Center, Shape=Sphere|Box|Capsule, Radius, Extent=(X=..,Y=..,Z=..), HalfHeight, Classes, Tags, ")
		TEXT("NamePattern, IncludeEnvironment, IncludeCenterActor, CheckLineOfSight, SightChannel, MaxActors."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&OnOverlapCommand));

	FAutoConsoleCommandWithWorldAndArgs CompareCommand(
		TEXT("scene.compare"),
		TEXT("scene.compare [Key=Value ...] [log=0|1]\n")
		TEXT("Compare the same actors across worlds (every play world by default: the PIE server and each client) and write the comparison as JSON under ")
		TEXT("<Project>/Saved/PlayCheck/Scene/, logging its path after '[PlayCheckScene] compare_file='. Keys are FPlayCheckSceneCompareQuery's fields: ")
		TEXT("Worlds=server,pie:1, Classes, Tags, NamePattern, IncludeEnvironment, Properties=Mesh.Materials[0].Tint, IncludeEffects=0|1, EffectPattern, ")
		TEXT("Collections=/Game/MPC_Team, OnlyDifferences=0|1, MaxActors=N."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&OnCompareCommand));

	FAutoConsoleCommandWithWorldAndArgs CollectionCommand(
		TEXT("scene.collection"),
		TEXT("scene.collection collection=<asset path> [world=<spec>] -- log a material parameter collection's values in the world, one JSON line."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&OnCollectionCommand));

	FAutoConsoleCommandWithWorldAndArgs WorldsCommand(
		TEXT("scene.worlds"),
		TEXT("scene.worlds -- log every world the engine has a context for, one JSON line each, with the spec world= takes."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&OnWorldsCommand));

	FAutoConsoleCommandWithWorldAndArgs RecordStartCommand(
		TEXT("scene.record.start"),
		TEXT("scene.record.start [Key=Value ...] [world=<spec>]\n")
		TEXT("Record the tracked actors' location, rotation and velocity every frame to <Project>/Saved/PlayCheck/Scene/Recordings/<Name>.pcsrec ")
		TEXT("(and a .jsonl beside it with WriteJsonLines=1), written on a background thread. Keys are FPlayCheckSceneRecordOptions' fields: ")
		TEXT("Name, Subject, Classes, Tags, NamePattern, IncludeEnvironment, Properties, CaptureLogs, LogVerbosity, LogCategories, RecordEffects, EveryNFrames, KeyframeEveryNSamples, PositionTolerance, ")
		TEXT("RotationTolerance, VelocityTolerance, WriteBinaryFile, WriteJsonLines, MaxMemoryMB. ")
		TEXT("Stop with scene.record.stop, which logs each path after '[PlayCheckScene] recording_file='."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&OnRecordStartCommand));

	FAutoConsoleCommandWithWorldAndArgs RecordStopCommand(
		TEXT("scene.record.stop"),
		TEXT("scene.record.stop [world=<spec>] -- stop the scene recording, finish writing its files and log the final status."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&OnRecordStopCommand));

	FAutoConsoleCommandWithWorldAndArgs RecordStatusCommand(
		TEXT("scene.record.status"),
		TEXT("scene.record.status [world=<spec>] -- log the scene recording's frames, actors, bytes, sampling cost and files."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&OnRecordStatusCommand));
}
}
