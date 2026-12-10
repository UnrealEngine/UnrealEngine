// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/EntityElementTypes.h"
#include "Mass/EntityQuery.h"
#include "Mass/Processor.h"

#include "MassDebuggerEditorTestTypes.generated.h"

/** Fragment used only by the Mass debugger editor subsystem tests. */
USTRUCT()
struct FMassDebuggerEditorTestFragment : public FMassFragment
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Test")
	int32 Value = 1;

	UPROPERTY(Transient)
	int32 TransientValue = 0;
};

/** Second fragment used only by the Mass debugger editor subsystem tests, to chain the test processors. */
USTRUCT()
struct FMassDebuggerEditorTestSecondFragment : public FMassFragment
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Test")
	int32 SecondValue = 0;
};

/** Sparse fragment used only by the Mass debugger editor subsystem tests. */
USTRUCT()
struct FMassDebuggerEditorTestSparseFragment : public FMassSparseFragment
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Test")
	int32 SparseValue = 0;
};

/** Tag used only by the Mass debugger editor subsystem tests. */
USTRUCT()
struct FMassDebuggerEditorTestTag : public FMassTag
{
	GENERATED_BODY()
};

/** Sparse tag used only by the Mass debugger editor subsystem tests. */
USTRUCT()
struct FMassDebuggerEditorTestSparseTag : public FMassSparseTag
{
	GENERATED_BODY()
};

/** Shared fragment used only by the Mass debugger editor subsystem tests. */
USTRUCT()
struct FMassDebuggerEditorTestSharedFragment : public FMassSharedFragment
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Test")
	int32 SharedValue = 0;
};

/** Const shared fragment used only by the Mass debugger editor subsystem tests. */
USTRUCT()
struct FMassDebuggerEditorTestConstSharedFragment : public FMassConstSharedFragment
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Test")
	int32 ConstSharedValue = 0;
};

/** Processor used only by the Mass debugger editor subsystem tests; registered with a test world by the test, never automatically. */
UCLASS()
class UMassDebuggerEditorTestWriterProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	UMassDebuggerEditorTestWriterProcessor();

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override {}
	virtual bool ShouldAllowQueryBasedPruning(const bool bRuntimeMode = true) const override { return false; }

	FMassEntityQuery EntityQuery;
};

/** Processor used only by the Mass debugger editor subsystem tests; reads what UMassDebuggerEditorTestWriterProcessor writes. */
UCLASS()
class UMassDebuggerEditorTestReaderProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	UMassDebuggerEditorTestReaderProcessor();

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override {}
	virtual bool ShouldAllowQueryBasedPruning(const bool bRuntimeMode = true) const override { return false; }

	FMassEntityQuery EntityQuery;
};

/**
 * Processor used only by the Mass debugger editor subsystem tests; reads what UMassDebuggerEditorTestReaderProcessor writes. Its second query
 * rejects every archetype through an archetype match override.
 */
UCLASS()
class UMassDebuggerEditorTestLastProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	UMassDebuggerEditorTestLastProcessor();

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override {}
	virtual bool ShouldAllowQueryBasedPruning(const bool bRuntimeMode = true) const override { return false; }

	FMassEntityQuery EntityQuery;
	FMassEntityQuery OverriddenQuery;
};
