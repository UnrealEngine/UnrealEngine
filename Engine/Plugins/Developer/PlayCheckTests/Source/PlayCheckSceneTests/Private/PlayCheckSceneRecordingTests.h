// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "PlayCheckSceneTests.h"

#include "PlayCheckSceneRecordingTests.generated.h"

class UPlayCheckSceneRecorder;

/**
 * Scene recordings of the suite's transient world while things move: the test ticks the world itself, moving its
 * movers and reporting their velocity as a movement component would, and reads the frames back.
 */
UCLASS(Abstract)
class UPlayCheckSceneRecordingTestBase : public UPlayCheckSceneTestBase
{
	GENERATED_BODY()

public:
	virtual FString GetTags_Implementation() const override;
	virtual void Teardown_Implementation(UModularTestSuite* Suite) override;

protected:
	UPlayCheckSceneRecorder* GetRecorder(UModularTestSuite* Suite) const;

	/** Spawns a cube at Location that TickWorld moves at Velocity (cm/s) and reports that velocity. */
	AActor* SpawnMover(UModularTestSuite* Suite, const TCHAR* Name, const FVector& Location, const FVector& Velocity, const TArray<FName>& Tags = {});

	/**
	 * Ticks the world Frames times at DeltaSeconds. The engine loop does not run during a test, so this also steps the
	 * engine frame counter, which recordings stamp every frame with.
	 */
	void TickWorld(UModularTestSuite* Suite, int32 Frames, float DeltaSeconds = 1.0f / 30.0f);

	/** Starts recording with Options, failing the test with the reason if it cannot. */
	bool Start(UModularTestSuite* Suite, const FPlayCheckSceneRecordOptions& Options);

	/** Stops recording, failing the test if it cannot. */
	FPlayCheckSceneRecordingStatus Stop(UModularTestSuite* Suite);

	/** The recording's frames, failing the test if they cannot be read. */
	FPlayCheckSceneFrames Frames(UModularTestSuite* Suite, TOptional<int64> FromFrame = {}, TOptional<int64> ToFrame = {}, int32 Every = 1,
		const FString& NamePattern = TEXT(""), int32 MaxFrames = 1000);

	/** The entry for actor Name in one frame, or null. */
	static const FPlayCheckSceneFrameActor* FrameActor(const FPlayCheckSceneFrame& Frame, const FString& Name);

	static FPlayCheckSceneRecordOptions InMemory(const TCHAR* Subject = TEXT("point:0,0,0"));

private:
	struct FMover
	{
		TObjectPtr<AActor> Actor;
		FVector Velocity = FVector::ZeroVector;
	};
	TArray<FMover> Movers;
};

UCLASS()
class UPlayCheckSceneTest_RecordsMovingActor : public UPlayCheckSceneRecordingTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Records a moving actor every frame")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_FindsWhenSomethingHappened : public UPlayCheckSceneRecordingTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Finds the frame a mover crosses a line")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_WritesOnlyWhatMoved : public UPlayCheckSceneRecordingTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Writes still actors only on keyframes")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_SeeksFromKeyframe : public UPlayCheckSceneRecordingTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Reads late frames from the keyframe before them")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_TracksSpawnsAndDestroys : public UPlayCheckSceneRecordingTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Tracks actors spawned and destroyed while recording")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_RecordsFilteredAndEveryN : public UPlayCheckSceneRecordingTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Records only filtered actors, every Nth frame")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_WritesBinaryAndJsonLines : public UPlayCheckSceneRecordingTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Writes binary and JSON Lines files that read back the same")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_FailedStartKeepsRecording : public UPlayCheckSceneRecordingTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: A failed start keeps the previous recording and its file")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_ReportsFailedFileWrite : public UPlayCheckSceneRecordingTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: A file that cannot be finished is reported, not passed off as complete")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_ConsoleSetsAnyOption : public UPlayCheckSceneRecordingTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Console commands set any option field by name")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_RecordingRefusals : public UPlayCheckSceneRecordingTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Refuses recording calls it cannot honour")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_RecordsPropertyChanges : public UPlayCheckSceneRecordingTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Records game properties when they change, and reads them back from any frame")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_WritesJsonLinesByDefault : public UPlayCheckSceneRecordingTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Writes a JSON Lines file of every frame by default, and not when asked")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_RecordsAPropertyGoingAway : public UPlayCheckSceneRecordingTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Records a property going away on a keyframe, for every reader")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_ReadsIndexedPathsAcrossClasses : public UPlayCheckSceneRecordingTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Reads indexed paths on actors of different classes in one recording")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_RecordsLogLinesOnTheTimeline : public UPlayCheckSceneRecordingTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Records log lines with the frame and time they were logged in")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_RecordsOnlyWantedLogLines : public UPlayCheckSceneRecordingTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Records only the log lines it was asked for, and none when off")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_LogLinesInFilesAndTimelines : public UPlayCheckSceneRecordingTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Writes log lines to both files and merges recordings by server time")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_RoutesLogLinesByPIEWorld : public UPlayCheckSceneRecordingTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Records its own PIE world's log lines, not another's")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_ReportsStartAndPropertiesNotFound : public UPlayCheckSceneRecordingTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Reports the start frame before any sample, and an empty PropertiesNotFound when all were found")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};
