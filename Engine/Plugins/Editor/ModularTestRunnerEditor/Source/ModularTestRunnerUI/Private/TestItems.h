// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AutomationState.h"
#include "ModularTestConfig.h"
#include "ModularTestViewModel.h"
#include "TestItemDetails.h"
#include "Widgets/Input/SCheckBox.h"

#if WITH_MODULAR_TEST_RUNNER

class UModularTestSuite;
class UModularTest;
struct ITestItemVisitor;

enum class EPluginMountState : uint8
{
	Unmounted,
	Mounting,
	Mounted,
	MountFailed
};

class FTestItemBase : public TSharedFromThis<FTestItemBase>
{
public:

	enum EItemType : int
	{
		Plugin,
		Suite,
		Test
	};

	virtual ~FTestItemBase() = default;

	virtual EItemType GetType() = 0;
	virtual FName GetPathKey() const = 0;
	virtual void Accept(ITestItemVisitor& Visitor) = 0;

	FString GetDisplayName() const { return DisplayName; }
	FString GetPluginName() const { return PluginName; }
	const TArray<TSharedPtr<FTestItemBase>>& GetChildren() const { return Children; }
	TArray<TSharedRef<FTestLogMessage>> GetMessageLogs() const;
	EMTFTestContext GetContext() const { return Context; }
	bool IsValid() const;
	bool IsChecked() const { return bChecked; }
	void SetChecked(bool bNewChecked);
	virtual bool IsRunByDefault() const { return true; }

	void AddChild(const TSharedPtr<FTestItemBase>& Child);
	void AddMessageLog(const FTestLogMessage& Message);
	void ClearMessageLog();

	virtual EAutomationState GetStatus() const;
	virtual void SetStatus(EAutomationState NewStatus) {}
	virtual void ClearResults();
	virtual ECheckBoxState GetCheckState();

protected:
	FString DisplayName;
	FString PluginName;
	bool bChecked = true;
	EMTFTestContext Context = EMTFTestContext::None;
	TArray<TSharedPtr<FTestItemBase>> Children;
	TArray<TSharedRef<FTestLogMessage>> LogMessages;

	virtual void CountCheckedRecursive(int32& OutChecked, int32& OutUnchecked) const;
};

class FPluginItem : public FTestItemBase
{
public:
	FPluginItem(const FString& InPluginName, EPluginMountState InMountState, const FModularTestUnresolvedPluginRef& InRef, bool bInAllEntryRefsLocal);

	virtual EItemType GetType() override { return Plugin; }
	virtual FName GetPathKey() const override;
	virtual void Accept(ITestItemVisitor& Visitor) override;
	FPluginDetails GetDetails() const { return Details; }

	EPluginMountState GetMountState() const { return MountState; }
	void SetMountState(EPluginMountState NewMountState);
	void ResetMountStateToPrior();
	const FModularTestUnresolvedPluginRef& GetRef() const { return Ref; }
	bool AreAllEntryRefsLocal() const { return bAllEntryRefsLocal; }
	bool CanMount() const { return MountState == EPluginMountState::Unmounted || MountState == EPluginMountState::MountFailed; }
	void SetCompanionEntries(TArray<FString> InEntries);

private:
	FPluginDetails Details;
	FModularTestUnresolvedPluginRef Ref;
	EPluginMountState MountState = EPluginMountState::Mounted;
	EPluginMountState PriorMountState = EPluginMountState::Unmounted;
	bool bAllEntryRefsLocal = true;
};

class FSuiteItem : public FTestItemBase
{
public:
	FSuiteItem(const FString& InPluginName, const UModularTestSuite* InSuite);

	virtual EItemType GetType() override { return Suite; }
	virtual FName GetPathKey() const override;
	virtual EAutomationState GetStatus() const override;
	virtual void SetStatus(EAutomationState NewStatus) override;
	virtual void ClearResults() override;
	virtual void Accept(ITestItemVisitor& Visitor) override;
	void ResetLifecycleStatus() { LifecycleStatus = EAutomationState::NotRun; }
	EAutomationState GetLifecycleStatus() const { return LifecycleStatus; }
	FSuiteDetails GetDetails() const { return Details; }
	UClass* GetClass() const { return Class.Get(); }

private:
	FSuiteDetails Details;
	TWeakObjectPtr<UClass> Class;
	EAutomationState LifecycleStatus = EAutomationState::NotRun;
};

class FTestCaseItem : public FTestItemBase
{
public:
	FTestCaseItem(const FString& InPluginName, const UModularTestSuite*, const UModularTest* InTest);

	virtual EItemType GetType() override { return Test; }
	virtual FName GetPathKey() const override;
	virtual EAutomationState GetStatus() const override;
	virtual void SetStatus(EAutomationState NewStatus) override;
	virtual ECheckBoxState GetCheckState() override;
	virtual bool IsRunByDefault() const override { return bRunByDefault; }
	virtual void ClearResults() override;
	virtual void Accept(ITestItemVisitor& Visitor) override;
	FTestCaseDetails GetDetails() const { return Details; }
	UClass* GetClass() const { return Class.Get(); }
	int32 GetRunPathCount() const { return RunPathCount; }
	void SetRunPathCount(int32 InRunPathCount) { RunPathCount = InRunPathCount; }

protected:
	virtual void CountCheckedRecursive(int32& OutChecked, int32& OutUnchecked) const override;

private:
	FTestCaseDetails Details;
	FString SuiteName;
	EAutomationState Status = EAutomationState::NotRun;
	TWeakObjectPtr<UClass> Class;
	bool bRunByDefault = true;
	int32 RunPathCount = 1;
};

struct ITestItemVisitor
{
	virtual ~ITestItemVisitor() = default;
	virtual void Visit(TSharedRef<FPluginItem> Item) {}
	virtual void Visit(TSharedRef<FSuiteItem> Item) {}
	virtual void Visit(TSharedRef<FTestCaseItem> Item) {}

	void VisitAll(const TArray<TSharedPtr<FTestItemBase>>& Items);
	void VisitRecursive(const TSharedPtr<FTestItemBase>& Item);
	void VisitRecursive(const TArray<TSharedPtr<FTestItemBase>>& Items);
};

#endif // WITH_MODULAR_TEST_RUNNER
