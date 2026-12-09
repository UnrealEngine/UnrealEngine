// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/AutomationTest.h"
#include "ModularTest.h"
#include "ModularNativeTestHost.generated.h"

/** One MTF_ engine test as a modular test; the engine judges each row and the host copies its verdict. Never discovered as a class. */
UCLASS(NotBlueprintable, Transient)
class UModularNativeTestHost : public UModularTest
{
	GENERATED_BODY()

public:
	void Bind(FAutomationTestBase& InNativeTest, FName InOwningModule);

	/** Ends any row in flight and forgets the test; the runner calls it when the test leaves the native test index. */
	void Unbind();

	FAutomationTestBase* GetNativeTest() const;

	FName GetOwningModule() const;

	/** Why a test with these flags cannot run where only AvailableFeatures exist, by the engine's own listing rule; empty when it can. */
	static FString GetUnavailableFeatureReason(EAutomationTestFlags TestFlags, EAutomationTestFlags AvailableFeatures);

	virtual bool EnumerateRowPaths(TArray<FString>& OutRowPaths) override;
	virtual bool UsesOwnTestPaths() const override;
	virtual void RunRow(const FString& RowPath, UModularTestSuite* Suite) override;
	virtual bool IsJudgedByEngine() const override;
	virtual bool ConsumeEngineBeganRow() override;
	virtual FString GetControllerTestName(const FString& RowPath) const override;
	virtual EAutomationTestFlags GetRowFlags(const FString& RowPath) const override;
	virtual void AbandonRow() override;

	virtual FText GetDisplayName_Implementation() const override;
	virtual EMTFTestContext GetRequiredContext_Implementation() const override;
	virtual bool ShouldSkip_Implementation(FString& OutReason) const override;
	virtual float GetPhaseTimeout_Implementation() const override;
	virtual bool IsTestComplete_Implementation() override;
	virtual void Teardown_Implementation(UModularTestSuite* Suite) override;

private:
	void BuildRowsIfNeeded() const;

	const FAutomationTestInfo* FindRow(const FString& RowPath) const;

	void FinishRow();

	// The engine's static instance of the test, owned by the declaring module, never by this host.
	FAutomationTestBase* NativeTest = nullptr;

	FName OwningModule;

	// GenerateTestNames runs the test's GetTests, which can be slow (specs walk their definitions), so it runs once per host.
	mutable TArray<FAutomationTestInfo> Rows;
	mutable bool bRowsBuilt = false;

	bool bRowActive = false;

	// Set when BeginHostedTest takes a row; a row it never began (skipped, refused) has no engine start/end events.
	bool bEngineBeganRow = false;
};
