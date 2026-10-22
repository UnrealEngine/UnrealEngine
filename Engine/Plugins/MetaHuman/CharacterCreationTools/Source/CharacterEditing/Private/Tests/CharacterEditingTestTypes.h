// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Core
#include "Containers/Array.h"
#include "Misc/NotNull.h"

// CoreUObject
#include "UObject/NameTypes.h"
#include "UObject/Object.h"
#include "UObject/WeakObjectPtr.h"

// CharacterEditTools
#include "Tools/CharacterEditAssetLock.h"
#include "Tools/CharacterEditToolBase.h"

// CharacterEditing
#include "CharacterEditToolProvider.h"

#include "CharacterEditingTestTypes.generated.h"

class UAsyncFunctionResultVoid;
class UCharacterEditToolRegistry;

/** Stand-in asset type for subsystem tests, so they need no content. */
UCLASS(Transient, MinimalAPI, HideDropdown)
class UCharacterEditingTestAsset : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(meta = (PythonReadOnly))
	int32 EditCount = 0;
};

/** Minimal tool whose operations exercise the asset lock from Python. */
UCLASS(Transient, MinimalAPI, HideDropdown)
class UCharacterEditingTestTool : public UCharacterEditToolBase
{
	GENERATED_BODY()

public:
	/** Increments the asset's edit count as one complete operation. */
	UFUNCTION(meta = (PythonCallable), Category = "Character Editing Test")
	UAsyncFunctionResultVoid* Edit();

	/** Starts an operation that stays in flight until FinishHeldOperation, standing in for async work. */
	UFUNCTION(meta = (PythonCallable), Category = "Character Editing Test")
	bool StartHeldOperation();

	UFUNCTION(meta = (PythonCallable), Category = "Character Editing Test")
	void FinishHeldOperation();

	//~Begin UCharacterEditToolBase interface
	virtual void Shutdown() override;
	//~End UCharacterEditToolBase interface

	bool IsShutDown() const;

protected:
	//~Begin UCharacterEditToolBase interface
	virtual void ReconcileAfterUndo() override;
	//~End UCharacterEditToolBase interface

private:
	FCharacterEditOperation HeldOperation;
	bool bIsShutDown = false;
};

/** Provides one test tool per asset and counts its calls, so tests can check session lifetime. */
UCLASS(Transient, MinimalAPI, HideDropdown)
class UCharacterEditingTestProvider : public UCharacterEditToolProvider
{
	GENERATED_BODY()

public:
	static const FName ToolName;

	//~Begin UCharacterEditToolProvider interface
	virtual TArray<FName> GetToolNames(const UObject* InAsset) const override;
	virtual UCharacterEditToolRegistry* CreateTools(UObject* InAsset) override;
	virtual void ReleaseTools(UObject* InAsset, TNotNull<UCharacterEditToolRegistry*> InTools) override;
	//~End UCharacterEditToolProvider interface

	int32 CreateCount = 0;
	int32 ReleaseCount = 0;
};

/** A second provider that supplies a tool under the same name as UCharacterEditingTestProvider. */
UCLASS(Transient, MinimalAPI, HideDropdown)
class UCharacterEditingDuplicateTestProvider : public UCharacterEditingTestProvider
{
	GENERATED_BODY()
};

/** An abstract provider that names a tool, which sessions can never create because they skip abstract providers. */
UCLASS(Transient, MinimalAPI, Abstract, HideDropdown)
class UCharacterEditingAbstractTestProvider : public UCharacterEditingTestProvider
{
	GENERATED_BODY()

public:
	static const FName HiddenToolName;

	//~Begin UCharacterEditToolProvider interface
	virtual TArray<FName> GetToolNames(const UObject* InAsset) const override;
	//~End UCharacterEditToolProvider interface
};

/** Ends the session it is creating tools for, as a provider that calls back into the subsystem could. */
UCLASS(Transient, MinimalAPI, HideDropdown)
class UCharacterEditingReentrantTestProvider : public UCharacterEditingTestProvider
{
	GENERATED_BODY()

public:
	/** The tool the last CreateTools made, so a test can check it was released. */
	static TWeakObjectPtr<UCharacterEditingTestTool> LastCreatedTool;

	//~Begin UCharacterEditToolProvider interface
	virtual UCharacterEditToolRegistry* CreateTools(UObject* InAsset) override;
	//~End UCharacterEditToolProvider interface
};

/** Leaves its tools running when a session ends, as a provider whose tools an asset editor also uses does. */
UCLASS(Transient, MinimalAPI, HideDropdown)
class UCharacterEditingKeepAliveTestProvider : public UCharacterEditingTestProvider
{
	GENERATED_BODY()

public:
	//~Begin UCharacterEditToolProvider interface
	virtual void ReleaseTools(UObject* InAsset, TNotNull<UCharacterEditToolRegistry*> InTools) override;
	//~End UCharacterEditToolProvider interface
};
