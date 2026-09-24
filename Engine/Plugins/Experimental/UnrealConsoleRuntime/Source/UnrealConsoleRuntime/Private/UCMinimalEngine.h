// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Editor/EditorEngine.h"
#include "UObject/ObjectMacros.h"

#include "UCMinimalEngine.generated.h"

class IEngineLoop;

/**
 * An engine that exists without being initialized.
 *
 * The curated headless boot never runs FEngineLoop, so it has no engine object, and code that
 * dereferences GEngine or GEditor unconditionally faults. Many of those sites want the object
 * rather than anything it configures - the level-instance editor module, for instance, only
 * asserts that GEditor is set. This class supplies that object at a fraction of UEngine::Init,
 * which would otherwise bring up rendering, audio, HMD, analytics, the asset manager and the
 * special-material set, and hard-fail on LoadModuleChecked calls this host's module set cannot
 * satisfy.
 *
 * Derived from UEditorEngine so the host can assign both GEngine and GEditor, matching what the
 * commandlet path already does in HandleCommandletExecution - which likewise leaves GUnrealEd
 * null. Not UGameEngine: its Init unconditionally builds a UGameInstance, which creates a world
 * context and a placeholder UWorld before any map is loaded, then a viewport client, a window
 * and a local player.
 *
 * Construct it, assign the globals, Init() it, and call PreExit() at shutdown - Init roots the
 * object itself, and PreExit deliberately does not unroot it or the world it made. Opt-in; the
 * host's default remains no engine at all.
 */
UCLASS(transient)
class UUnrealConsoleMinimalEngine : public UEditorEngine
{
	GENERATED_BODY()

public:

	UUnrealConsoleMinimalEngine(const FObjectInitializer& ObjectInitializer);

	//~ Begin UEngine Interface

	/**
	 * Does not call Super. Brings up the engine-loop back pointer, FURL statics, the root-set entry,
	 * the engine and editor subsystem collections, and an EWorldType::Editor world context holding a
	 * rooted, uninitialized UWorld.
	 *
	 * Note the global side effects: this registers a world context on the engine and overwrites
	 * GWorld, because the editor scripting path reads both.
	 */
	virtual void Init(IEngineLoop* InEngineLoop) override;

	/**
	 * Does not call Super. Broadcasts OnEnginePreExit, cleans up the editor world, and tears down both
	 * subsystem collections. Must run before the exit purge.
	 *
	 * Not a full reversal of Init, by design: the engine object and the editor world stay rooted, the
	 * world context stays registered and GWorld keeps pointing at it, because the stock engine leaves
	 * all of that standing through module shutdown and modules unloading afterwards still expect it.
	 * The exit purge is what finally frees them.
	 */
	virtual void PreExit() override;

	/**
	 * This host has no frame loop, so there is nothing to advance, and UEditorEngine::Tick drives
	 * a great deal the host never sets up.
	 */
	virtual void Tick(float DeltaSeconds, bool bIdleMode) override;

	//~ End UEngine Interface
};
