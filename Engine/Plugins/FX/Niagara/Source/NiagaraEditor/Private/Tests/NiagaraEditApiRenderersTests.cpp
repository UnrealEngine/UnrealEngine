// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetOperations/NiagaraRendererAssetOperations.h"
#include "AssetOperations/NiagaraSimulationStageAssetOperations.h"
#include "Blueprint/ScriptExceptionCapture.h"
#include "EditApi/NiagaraEditApiLightweight.h"
#include "EditApi/NiagaraEditApiRenderers.h"
#include "EditApi/NiagaraEditApiSubsystem.h"
#include "EditApi/NiagaraEditApiUtilities.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Engine/StaticMesh.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Materials/MaterialInterface.h"
#include "Misc/ScopeExit.h"
#include "NiagaraComponentRendererProperties.h"
#include "NiagaraEditorSettings.h"
#include "NiagaraEditorTestUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterEditorData.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraExternalSystemEditorUtilities.h"
#include "NiagaraMeshRendererProperties.h"
#include "NiagaraRibbonRendererProperties.h"
#include "NiagaraScript.h"
#include "NiagaraScriptMergeManager.h"
#include "NiagaraSimulationStageBase.h"
#include "NiagaraSpriteRendererProperties.h"
#include "NiagaraStackEditorData.h"
#include "NiagaraSystem.h"
#include "ScopedTransaction.h"
#include "Stateless/NiagaraStatelessEmitter.h"
#include "Templates/UniquePtr.h"
#include "UObject/PropertyAccessUtil.h"
#include "UObject/StrongObjectPtr.h"
#include "ViewModels/HierarchyEditor/NiagaraSummaryViewViewModel.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"

namespace NiagaraEditApiRenderersTestsPrivate
{

/** The API as Python reaches it, unreal.get_editor_subsystem(unreal.NiagaraEditApiSubsystem).renderers. */
UNiagaraEditApiRenderers* Api()
{
	return GEditor->GetEditorSubsystem<UNiagaraEditApiSubsystem>()->Renderers;
}

/** A unit diamond with zeroed normals and a V that generation never produces. */
TArray<FNiagaraRibbonShapeCustomVertex> MakeDiamondShape()
{
	TArray<FNiagaraRibbonShapeCustomVertex> Vertices;
	for (const FVector2f& Position : { FVector2f(1.0f, 0.0f), FVector2f(0.0f, 1.0f), FVector2f(-1.0f, 0.0f), FVector2f(0.0f, -1.0f) })
	{
		FNiagaraRibbonShapeCustomVertex& Vertex = Vertices.AddDefaulted_GetRef();
		Vertex.Position = Position;
		Vertex.TextureV = 0.7f;
	}
	return Vertices;
}

bool HasTextureV(const UNiagaraRibbonRendererProperties& Ribbon, const TArray<float>& Expected)
{
	if (Ribbon.CustomVertices.Num() != Expected.Num())
	{
		return false;
	}
	for (int32 Index = 0; Index < Expected.Num(); ++Index)
	{
		if (!FMath::IsNearlyEqual(Ribbon.CustomVertices[Index].TextureV, Expected[Index], 1e-4f))
		{
			return false;
		}
	}
	return true;
}

/** Writes a ribbon property with the notifications set_editor_property sends. */
void WriteRibbonProperty(UNiagaraRibbonRendererProperties& Ribbon, FName PropertyName, TFunctionRef<void()> Write)
{
	const FProperty* Property = UNiagaraRibbonRendererProperties::StaticClass()->FindPropertyByName(PropertyName);
	const TUniquePtr<FPropertyAccessChangeNotify> ChangeNotify = PropertyAccessUtil::BuildBasicChangeNotify(Property, &Ribbon, EPropertyAccessChangeNotifyMode::Always, EPropertyChangeType::ValueSet);
	PropertyAccessUtil::EmitPreChangeNotify(ChangeNotify.Get(), false);
	Write();
	PropertyAccessUtil::EmitPostChangeNotify(ChangeNotify.Get(), false);
}

}

BEGIN_DEFINE_SPEC(FNiagaraEditApiRenderersSpec, "Niagara.Editor.EditApi.Renderers", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TStrongObjectPtr<UNiagaraEmitter> BaseEmitter;
	TStrongObjectPtr<UNiagaraSystem> System;
	TStrongObjectPtr<UTransactor> OriginalTransactor;
	TStrongObjectPtr<UTransBuffer> Transactions;
	FNiagaraEmitterHandle EmitterHandle;
	UNiagaraRendererProperties* InheritedRenderer = nullptr;

	/** Script errors Call raised, which Python turns into exceptions. */
	FString CaptureScriptErrors(TFunction<void()>&& Call)
	{
		// The capture claims the error but ThrowScriptException still logs it, and these errors are expected.
		LOG_SCOPE_VERBOSITY_OVERRIDE(LogScript, ELogVerbosity::Error);
		FScopedScriptExceptionCapture Capture;
		FScopedScriptExceptionCapture::CallWithinScriptContext(MoveTemp(Call));
		return Capture.GetCapturedMessage();
	}

	void TestRaised(const TCHAR* What, TFunction<void()>&& Call, const FString& Needle)
	{
		const FString Error = CaptureScriptErrors(MoveTemp(Call));
		TestTrue(FString::Printf(TEXT("%s raises mentioning '%s': %s"), What, *Needle, *Error), !Error.IsEmpty() && Error.Contains(Needle));
	}

	void TestNotRaised(const TCHAR* What, TFunction<void()>&& Call)
	{
		const FString Error = CaptureScriptErrors(MoveTemp(Call));
		TestTrue(FString::Printf(TEXT("%s raises nothing: %s"), What, *Error), Error.IsEmpty());
	}

	const FNiagaraEmitterHandle& GetEmitterHandle() const
	{
		return System->GetEmitterHandles()[0];
	}

	TArray<UNiagaraRendererProperties*> Renderers() const
	{
		return TArray<UNiagaraRendererProperties*>(UE::Niagara::AssetOperations::GetRenderers(GetEmitterHandle()));
	}

	UNiagaraRendererProperties* Add(TSubclassOf<UNiagaraRendererProperties> RendererClass, int32 Index = INDEX_NONE)
	{
		return NiagaraEditApiRenderersTestsPrivate::Api()->AddRenderer(System.Get(), EmitterHandle, RendererClass, Index);
	}

	FString LastTransactionTitle() const
	{
		const FTransaction* Transaction = Transactions->GetQueueLength() > 0 ? Transactions->GetTransaction(Transactions->GetQueueLength() - 1) : nullptr;
		return Transaction ? Transaction->GetTitle().ToString() : FString();
	}
END_DEFINE_SPEC(FNiagaraEditApiRenderersSpec)

void FNiagaraEditApiRenderersSpec::Define()
{
	using namespace NiagaraEditApiRenderersTestsPrivate;

	BeforeEach([this]()
	{
		// Keep editor undo callbacks while isolating history from existing editor transactions.
		OriginalTransactor.Reset(GEditor->Trans.Get());
		Transactions.Reset(CastChecked<UTransBuffer>(GEditor->CreateTrans()));
		GEditor->Trans = Transactions.Get();
		BaseEmitter.Reset(FNiagaraEditorTestUtilities::CreateEmptyTestEmitter());
		BaseEmitter->bIsInheritable = true;
		// A renderer on the base emitter is inherited by the system's copy.
		BaseEmitter->AddRenderer(NewObject<UNiagaraSpriteRendererProperties>(BaseEmitter.Get(), NAME_None, RF_Transactional), BaseEmitter->GetExposedVersion().VersionGuid);
		System.Reset(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(BaseEmitter.Get()));
		EmitterHandle = GetEmitterHandle();
		InheritedRenderer = Renderers()[0];
		Transactions->Reset(NSLOCTEXT("NiagaraEditApiRenderersTests", "FixtureReady", "Renderer edit API fixture ready"));
	});

	AfterEach([this]()
	{
		InheritedRenderer = nullptr;
		System->KillAllActiveCompilations();
		// The shared merge cache must not retain keys for transient fixture emitters after teardown.
		FNiagaraScriptMergeManager::Get()->ClearMergeAdapterCache();
		System.Reset();
		BaseEmitter.Reset();
		GEditor->Trans = OriginalTransactor.Get();
		Transactions.Reset();
		OriginalTransactor.Reset();
	});

	It("Renderers are listed in stack order, added in place with editor defaults, moved and removed, each in one undoable step", [this]()
	{
		const UNiagaraEditorSettings* Settings = GetDefault<UNiagaraEditorSettings>();
		UNiagaraSpriteRendererProperties* Sprite = Cast<UNiagaraSpriteRendererProperties>(Add(UNiagaraSpriteRendererProperties::StaticClass()));
		UNiagaraMeshRendererProperties* Mesh = Cast<UNiagaraMeshRendererProperties>(Add(UNiagaraMeshRendererProperties::StaticClass(), 0));
		if (!TestNotNull(TEXT("The sprite is appended"), Sprite) || !TestNotNull(TEXT("The mesh is inserted"), Mesh))
		{
			return;
		}
		TestEqual(TEXT("Listing matches the emitter's order"), Api()->GetRenderers(System.Get(), EmitterHandle), TArray<UNiagaraRendererProperties*>({ Mesh, InheritedRenderer, Sprite }));
		TestEqual(TEXT("The sprite gets the editor's default material"), Sprite->Material.Get(), Cast<UMaterialInterface>(Settings->DefaultSpriteRendererMaterial.TryLoad()));
		TestTrue(TEXT("The mesh gets the editor's default mesh"), Mesh->Meshes.Num() == 1 && Mesh->Meshes[0].Mesh == Cast<UStaticMesh>(Settings->DefaultMeshRendererMesh.TryLoad()));
		TestTrue(TEXT("Added renderers are transactional"), Sprite->HasAnyFlags(RF_Transactional) && Mesh->HasAnyFlags(RF_Transactional));

		const int32 QueueLength = Transactions->GetQueueLength();
		TestNotRaised(TEXT("Moving the sprite first"), [this, Sprite]() { Api()->MoveRenderer(Sprite, 0); });
		TestEqual(TEXT("The moved renderer is first"), Renderers(), TArray<UNiagaraRendererProperties*>({ Sprite, Mesh, InheritedRenderer }));
		TestNotRaised(TEXT("Moving the sprite last"), [this, Sprite]() { Api()->MoveRenderer(Sprite, 2); });
		TestEqual(TEXT("The final index is where it ends up"), Renderers(), TArray<UNiagaraRendererProperties*>({ Mesh, InheritedRenderer, Sprite }));
		TestNotRaised(TEXT("Moving a renderer to where it is"), [this, Sprite]() { Api()->MoveRenderer(Sprite, 2); });
		TestEqual(TEXT("Two moves record two undo entries and a no-op none"), Transactions->GetQueueLength(), QueueLength + 2);

		TestNotRaised(TEXT("Removing"), [this, Mesh]() { Api()->RemoveRenderer(Mesh); });
		TestEqual(TEXT("The removed renderer is gone"), Renderers(), TArray<UNiagaraRendererProperties*>({ InheritedRenderer, Sprite }));
		TestTrue(TEXT("The removal can be undone"), GEditor->UndoTransaction());
		TestEqual(TEXT("Undo restores the renderer in place"), Renderers(), TArray<UNiagaraRendererProperties*>({ Mesh, InheritedRenderer, Sprite }));
		TestTrue(TEXT("The removal can be redone"), GEditor->RedoTransaction());
		TestEqual(TEXT("Redo removes it again"), Renderers(), TArray<UNiagaraRendererProperties*>({ InheritedRenderer, Sprite }));
	});

	It("Undoing an add removes the renderer, and undo titles name the emitter and the renderer", [this]()
	{
		const FString EmitterName = GetEmitterHandle().GetName().ToString();
		UNiagaraRendererProperties* Sprite = Add(UNiagaraSpriteRendererProperties::StaticClass());
		if (!TestNotNull(TEXT("A renderer is added"), Sprite))
		{
			return;
		}
		const FString SpriteName = UNiagaraSpriteRendererProperties::StaticClass()->GetDisplayNameText().ToString();
		TestTrue(FString::Printf(TEXT("The add's title '%s' names the emitter and the class"), *LastTransactionTitle()), LastTransactionTitle().Contains(TEXT("Add new renderer")) && LastTransactionTitle().Contains(EmitterName) && LastTransactionTitle().Contains(SpriteName));
		Api()->RemoveRenderer(Sprite);
		TestTrue(FString::Printf(TEXT("The removal's title '%s' names the emitter and the class"), *LastTransactionTitle()), LastTransactionTitle().Contains(TEXT("Delete renderer")) && LastTransactionTitle().Contains(EmitterName) && LastTransactionTitle().Contains(SpriteName));
		TestTrue(TEXT("The removal can be undone"), GEditor->UndoTransaction());
		TestTrue(TEXT("The add can be undone"), GEditor->UndoTransaction());
		TestEqual(TEXT("Undoing the add leaves only the inherited renderer"), Renderers(), TArray<UNiagaraRendererProperties*>({ InheritedRenderer }));
	});

	It("Writes that opt out of transacting join the caller's transaction as one undo step", [this]()
	{
		const int32 QueueLength = Transactions->GetQueueLength();
		UNiagaraRendererProperties* Sprite = nullptr;
		{
			const FScopedTransaction Transaction(NSLOCTEXT("NiagaraEditApiRenderersTests", "Batch", "Batch"));
			Sprite = Api()->AddRenderer(System.Get(), EmitterHandle, UNiagaraSpriteRendererProperties::StaticClass(), INDEX_NONE, false);
			if (Sprite)
			{
				Api()->MoveRenderer(Sprite, 0, false);
			}
		}
		if (!TestNotNull(TEXT("A renderer is added"), Sprite))
		{
			return;
		}
		TestEqual(TEXT("Both writes applied"), Renderers(), TArray<UNiagaraRendererProperties*>({ Sprite, InheritedRenderer }));
		TestEqual(TEXT("The batch is one undo entry"), Transactions->GetQueueLength(), QueueLength + 1);
		TestTrue(TEXT("Undoing it reverts both"), GEditor->UndoTransaction() && Renderers() == TArray<UNiagaraRendererProperties*>({ InheritedRenderer }));

		// A new transaction would replace the redo entry and keep the queue length, so start from an empty queue.
		Transactions->Reset(NSLOCTEXT("NiagaraEditApiRenderersTests", "Untransacted", "Untransacted add ready"));
		UNiagaraRendererProperties* Untransacted = Api()->AddRenderer(System.Get(), EmitterHandle, UNiagaraSpriteRendererProperties::StaticClass(), INDEX_NONE, false);
		TestNotNull(TEXT("An untransacted add still adds"), Untransacted);
		TestEqual(TEXT("An untransacted add outside a transaction records nothing"), Transactions->GetQueueLength(), 0);
	});

	It("Lightweight emitters list, add and remove only the renderers they can run", [this]()
	{
		const FNiagaraEmitterHandle LightweightHandle = GEditor->GetEditorSubsystem<UNiagaraEditApiSubsystem>()->Lightweight->AddLightweightEmitter(System.Get());
		const TArray<TSubclassOf<UNiagaraRendererProperties>> Classes = Api()->GetRendererClasses(System.Get(), LightweightHandle);
		TestTrue(TEXT("Sprites are offered to lightweight emitters"), Classes.Contains(UNiagaraSpriteRendererProperties::StaticClass()));
		TestFalse(TEXT("The component renderer is not offered to lightweight emitters"), Classes.Contains(UNiagaraComponentRendererProperties::StaticClass()));
		const bool bComponentVisible = GetDefault<UNiagaraEditorSettings>()->IsVisibleClass(UNiagaraComponentRendererProperties::StaticClass());
		TestEqual(TEXT("Standard emitters are offered the component renderer when this editor allows it"), Api()->GetRendererClasses(System.Get(), EmitterHandle).Contains(UNiagaraComponentRendererProperties::StaticClass()), bComponentVisible);
		for (const TSubclassOf<UNiagaraRendererProperties>& RendererClass : Classes)
		{
			TestTrue(FString::Printf(TEXT("%s supports lightweight emitters"), *GetNameSafe(RendererClass.Get())), RendererClass->HasMetaData(TEXT("SupportsStateless")));
		}

		const TArray<UNiagaraRendererProperties*> Before = Api()->GetRenderers(System.Get(), LightweightHandle);
		const int32 QueueLength = Transactions->GetQueueLength();
		TestRaised(TEXT("Adding a component renderer to a lightweight emitter"), [this, LightweightHandle]() { Api()->AddRenderer(System.Get(), LightweightHandle, UNiagaraComponentRendererProperties::StaticClass()); }, TEXT("is not a renderer emitter"));
		TestEqual(TEXT("A refused add records nothing"), Transactions->GetQueueLength(), QueueLength);

		UNiagaraRendererProperties* Sprite = Api()->AddRenderer(System.Get(), LightweightHandle, UNiagaraSpriteRendererProperties::StaticClass(), 0);
		if (!TestNotNull(TEXT("A sprite is added to the lightweight emitter"), Sprite))
		{
			return;
		}
		const TArray<UNiagaraRendererProperties*> After = Api()->GetRenderers(System.Get(), LightweightHandle);
		TestTrue(TEXT("The sprite is first in the lightweight emitter"), After.Num() == Before.Num() + 1 && After[0] == Sprite);
		TestTrue(TEXT("The sprite belongs to the lightweight emitter"), Sprite->GetOuter() == System->GetEmitterHandles()[1].GetStatelessEmitter());
		TestEqual(TEXT("The standard emitter is unchanged"), Renderers(), TArray<UNiagaraRendererProperties*>({ InheritedRenderer }));
		TestNotRaised(TEXT("Removing the lightweight sprite"), [Sprite]() { Api()->RemoveRenderer(Sprite); });
		TestEqual(TEXT("The lightweight emitter is back as it was"), Api()->GetRenderers(System.Get(), LightweightHandle), Before);
	});

	It("External edits add to and remove from lightweight emitters through the shared operations, and refuse what the stack refuses", [this]()
	{
		const FNiagaraEmitterHandle LightweightHandle = GEditor->GetEditorSubsystem<UNiagaraEditApiSubsystem>()->Lightweight->AddLightweightEmitter(System.Get());
		const TArray<UNiagaraRendererProperties*> Before = Api()->GetRenderers(System.Get(), LightweightHandle);
		FNiagaraExt_StackItemReference Location;
		Location.System = System.Get();
		Location.EmitterName = LightweightHandle.GetName();
		Location.RendererIndex = 0;

		FNiagaraExternalEditContext AddContext(System.Get());
		FNiagaraExt_RendererRef AddedRef;
		UNiagaraExternalEditUtilities::AddRenderer(Location, UNiagaraSpriteRendererProperties::StaticClass(), AddedRef, AddContext);
		TestTrue(FString::Printf(TEXT("The add reports no errors (%d)"), AddContext.Errors.Num()), AddContext.Errors.IsEmpty());
		const TArray<UNiagaraRendererProperties*> After = Api()->GetRenderers(System.Get(), LightweightHandle);
		TestTrue(TEXT("The sprite is added first to the lightweight emitter"), AddedRef.RendererIndex == 0 && After.Num() == Before.Num() + 1 && After[0]->IsA<UNiagaraSpriteRendererProperties>());

		FNiagaraExternalEditContext TopologyContext(System.Get());
		FNiagaraExt_EmitterTopology Topology;
		UNiagaraExternalEditUtilities::GetEmitterTopology(Location, Topology, TopologyContext);
		TestTrue(TEXT("The topology lists the lightweight emitter's renderers"), Topology.Renderers.Num() == After.Num() && Topology.Renderers.Num() > 0 && Topology.Renderers[0].RendererClass == UNiagaraSpriteRendererProperties::StaticClass());
		TestTrue(TEXT("The topology's classes include the added sprite"), Topology.RendererClasses.Contains(UNiagaraSpriteRendererProperties::StaticClass()));

		FNiagaraExternalEditContext RemoveContext(System.Get());
		Location.RendererIndex = AddedRef.RendererIndex;
		UNiagaraExternalEditUtilities::RemoveRenderer(Location, RemoveContext);
		TestTrue(FString::Printf(TEXT("The removal reports no errors (%d)"), RemoveContext.Errors.Num()), RemoveContext.Errors.IsEmpty());
		TestEqual(TEXT("The returned index removes the added sprite"), Api()->GetRenderers(System.Get(), LightweightHandle), Before);

		FNiagaraExternalEditContext RefusedAddContext(System.Get());
		FNiagaraExt_RendererRef RefusedRef;
		UNiagaraExternalEditUtilities::AddRenderer(Location, UNiagaraComponentRendererProperties::StaticClass(), RefusedRef, RefusedAddContext);
		TestFalse(TEXT("A component renderer on a lightweight emitter is refused with an error"), RefusedAddContext.Errors.IsEmpty());
		TestEqual(TEXT("The refused add changes nothing"), Api()->GetRenderers(System.Get(), LightweightHandle), Before);

		FNiagaraExt_StackItemReference InheritedLocation;
		InheritedLocation.System = System.Get();
		InheritedLocation.EmitterName = GetEmitterHandle().GetName();
		InheritedLocation.RendererIndex = 0;
		FNiagaraExternalEditContext InheritedContext(System.Get());
		UNiagaraExternalEditUtilities::RemoveRenderer(InheritedLocation, InheritedContext);
		TestFalse(TEXT("Removing an inherited renderer is refused with an error"), InheritedContext.Errors.IsEmpty());
		TestEqual(TEXT("The inherited renderer stays"), Renderers(), TArray<UNiagaraRendererProperties*>({ InheritedRenderer }));
	});

	It("Classes the editor hides, as UEFN hides the component renderer, are neither offered nor added", [this]()
	{
		UNiagaraEditorSettings* Settings = GetMutableDefault<UNiagaraEditorSettings>();
		const UClass* ComponentClass = UNiagaraComponentRendererProperties::StaticClass();
		if (!Settings->IsVisibleClass(ComponentClass))
		{
			AddInfo(TEXT("This editor already hides the component renderer; the restriction is covered by the editor's own filter."));
			TestFalse(TEXT("A hidden component renderer is not offered"), Api()->GetRendererClasses(System.Get(), EmitterHandle).Contains(ComponentClass));
			TestRaised(TEXT("Adding the hidden component renderer"), [this]() { Add(UNiagaraComponentRendererProperties::StaticClass()); }, TEXT("is not a renderer emitter"));
			return;
		}

		// A visible component renderer means no restrictive filter is bound, so the empty delegate is the one to restore.
		Settings->SetOnIsClassVisible(UNiagaraEditorSettings::FOnIsClassAllowed::CreateLambda([ComponentClass](const UClass* InClass) { return InClass != ComponentClass; }));
		ON_SCOPE_EXIT
		{
			GetMutableDefault<UNiagaraEditorSettings>()->SetOnIsClassVisible(UNiagaraEditorSettings::FOnIsClassAllowed());
		};

		TestFalse(TEXT("A hidden class is not offered"), Api()->GetRendererClasses(System.Get(), EmitterHandle).Contains(ComponentClass));
		TestTrue(TEXT("Visible classes are still offered"), Api()->GetRendererClasses(System.Get(), EmitterHandle).Contains(UNiagaraSpriteRendererProperties::StaticClass()));
		TestRaised(TEXT("Adding a hidden class"), [this]() { Add(UNiagaraComponentRendererProperties::StaticClass()); }, TEXT("is not a renderer emitter"));
		TestEqual(TEXT("Nothing is added"), Renderers(), TArray<UNiagaraRendererProperties*>({ InheritedRenderer }));
	});

	It("Bad classes, indices, handles and renderers are refused without a change or a transaction", [this]()
	{
		const int32 QueueLength = Transactions->GetQueueLength();
		TestRaised(TEXT("The abstract base class"), [this]() { Add(UNiagaraRendererProperties::StaticClass()); }, TEXT("use one of"));
		TestRaised(TEXT("A null class"), [this]() { Add(nullptr); }, TEXT("None"));
		TestRaised(TEXT("An index past the end"), [this]() { Add(UNiagaraSpriteRendererProperties::StaticClass(), 2); }, TEXT("has 1 renderer, so use 0 to 1"));
		TestRaised(TEXT("A negative index other than -1"), [this]() { Add(UNiagaraSpriteRendererProperties::StaticClass(), -2); }, TEXT("out of range"));
		const FNiagaraEmitterHandle UnknownHandle(EmitterHandle.GetInstance());
		TArray<UNiagaraRendererProperties*> Listed = { nullptr };
		TestRaised(TEXT("An unknown handle"), [this, &Listed, &UnknownHandle]() { Listed = Api()->GetRenderers(System.Get(), UnknownHandle); }, UE::Niagara::EditApi::FormatId(UnknownHandle.GetId()));
		TestTrue(TEXT("An unknown handle lists nothing"), Listed.IsEmpty());
		TestRaised(TEXT("Classes for an unknown handle"), [this, &UnknownHandle]() { Api()->GetRendererClasses(System.Get(), UnknownHandle); }, UE::Niagara::EditApi::FormatId(UnknownHandle.GetId()));
		TestRaised(TEXT("A null system"), [this]() { Api()->GetRenderers(nullptr, EmitterHandle); }, TEXT("null"));
		TStrongObjectPtr<UNiagaraSystem> Duplicate(DuplicateObject<UNiagaraSystem>(System.Get(), GetTransientPackage()));
		const FNiagaraEmitterHandle& DuplicateHandle = Duplicate->GetEmitterHandles()[0];
		TestEqual(TEXT("The duplicate keeps the handle's id"), DuplicateHandle.GetId(), EmitterHandle.GetId());
		TestRaised(TEXT("A duplicated system's handle"), [this, &DuplicateHandle]() { Api()->AddRenderer(System.Get(), DuplicateHandle, UNiagaraSpriteRendererProperties::StaticClass()); }, TEXT("another system"));
		TestRaised(TEXT("A null renderer to remove"), []() { Api()->RemoveRenderer(nullptr); }, TEXT("null"));
		TestRaised(TEXT("A null renderer to move"), []() { Api()->MoveRenderer(nullptr, 0); }, TEXT("null"));
		TestRaised(TEXT("Moving out of range"), [this]() { Api()->MoveRenderer(InheritedRenderer, 5); }, TEXT("out of range"));
		UNiagaraRendererProperties* AssetRenderer = BaseEmitter->GetLatestEmitterData()->GetRenderers()[0];
		TestRaised(TEXT("A renderer of an emitter asset"), [AssetRenderer]() { Api()->RemoveRenderer(AssetRenderer); }, TEXT("belongs to an emitter asset"));
		TestEqual(TEXT("Refusals record nothing"), Transactions->GetQueueLength(), QueueLength);
		TestEqual(TEXT("Refusals change nothing"), Renderers(), TArray<UNiagaraRendererProperties*>({ InheritedRenderer }));
	});

	It("Inherited renderers and removed renderers are refused", [this]()
	{
		TestRaised(TEXT("Removing an inherited renderer"), [this]() { Api()->RemoveRenderer(InheritedRenderer); }, TEXT("can only be removed there"));
		UNiagaraRendererProperties* Local = Add(UNiagaraSpriteRendererProperties::StaticClass());
		if (!TestNotNull(TEXT("A local renderer is added"), Local))
		{
			return;
		}
		TestRaised(TEXT("Moving an inherited renderer"), [this]() { Api()->MoveRenderer(InheritedRenderer, 1); }, TEXT("can only be moved there"));
		TestNotRaised(TEXT("Moving an inherited renderer to where it already is"), [this]() { Api()->MoveRenderer(InheritedRenderer, 0); });
		TestEqual(TEXT("The inherited renderer stays"), Renderers(), TArray<UNiagaraRendererProperties*>({ InheritedRenderer, Local }));
		Api()->RemoveRenderer(Local);
		TestRaised(TEXT("Removing a removed renderer"), [Local]() { Api()->RemoveRenderer(Local); }, TEXT("no longer one of its emitter's renderers"));
		TestRaised(TEXT("Moving a removed renderer"), [Local]() { Api()->MoveRenderer(Local, 0); }, Local->GetName());
	});

	It("Copying a renderer adds an independent copy in place with its display name and note, in one undoable step", [this]()
	{
		UNiagaraRendererProperties* Sprite = Add(UNiagaraSpriteRendererProperties::StaticClass());
		UNiagaraEmitterEditorData* EditorData = Cast<UNiagaraEmitterEditorData>(GetEmitterHandle().GetEmitterData()->GetEditorData());
		if (!TestNotNull(TEXT("A renderer is added"), Sprite) || !TestNotNull(TEXT("The emitter has editor data"), EditorData))
		{
			return;
		}
		const FText DisplayName = NSLOCTEXT("NiagaraEditApiRenderersTests", "Sparks", "Sparks");
		FNiagaraStackNoteData Note;
		Note.MessageHeader = NSLOCTEXT("NiagaraEditApiRenderersTests", "CopyNoteHeader", "Sparks note");
		const FString SourceKey = FNiagaraStackGraphUtilities::StackKeys::GenerateStackRendererEditorDataKey(*Sprite);
		EditorData->GetStackEditorData().SetStackEntryDisplayName(SourceKey, DisplayName);
		EditorData->GetStackEditorData().AddOrReplaceStackNote(SourceKey, Note);
		Sprite->SortOrderHint = 7;
		Transactions->Reset(NSLOCTEXT("NiagaraEditApiRenderersTests", "CopyReady", "Copy ready"));

		UNiagaraRendererProperties* Copy = Api()->CopyRenderer(System.Get(), EmitterHandle, Sprite, 0);
		if (!TestNotNull(TEXT("The copy is added"), Copy))
		{
			return;
		}
		TestEqual(TEXT("The copy is inserted at the index"), Renderers(), TArray<UNiagaraRendererProperties*>({ Copy, InheritedRenderer, Sprite }));
		TestTrue(TEXT("The copy is a new renderer of the source's class with a new merge id"), Copy != Sprite && Copy->GetClass() == Sprite->GetClass() && Copy->GetMergeId() != Sprite->GetMergeId());
		TestEqual(TEXT("The copy takes the source's settings"), Copy->SortOrderHint, 7);
		Copy->SortOrderHint = 3;
		TestEqual(TEXT("Editing the copy leaves the source alone"), Sprite->SortOrderHint, 7);
		TestEqual(TEXT("The copy is one undo entry"), Transactions->GetQueueLength(), 1);
		TestTrue(FString::Printf(TEXT("The title '%s' names the copy"), *LastTransactionTitle()), LastTransactionTitle().Contains(TEXT("Copy renderer")));
		const FString CopyKey = FNiagaraStackGraphUtilities::StackKeys::GenerateStackRendererEditorDataKey(*Copy);
		const FText* CopyDisplayName = EditorData->GetStackEditorData().GetStackEntryDisplayName(CopyKey);
		TestTrue(TEXT("The copy keeps the display name"), CopyDisplayName != nullptr && CopyDisplayName->EqualTo(DisplayName));
		const TOptional<FNiagaraStackNoteData> CopyNote = EditorData->GetStackEditorData().GetStackNote(CopyKey);
		TestTrue(TEXT("The copy keeps the note"), CopyNote.IsSet() && CopyNote->MessageHeader.EqualTo(Note.MessageHeader));
		TestNotRaised(TEXT("Removing the copy of an inherited renderer"), [this]()
		{
			UNiagaraRendererProperties* InheritedCopy = Api()->CopyRenderer(System.Get(), EmitterHandle, InheritedRenderer);
			Api()->RemoveRenderer(InheritedCopy);
		});
		Transactions->Reset(NSLOCTEXT("NiagaraEditApiRenderersTests", "UndoReady", "Undo ready"));
		const TArray<UNiagaraRendererProperties*> BeforeCopy = Renderers();
		UNiagaraRendererProperties* AppendedCopy = Api()->CopyRenderer(System.Get(), EmitterHandle, Sprite);
		TestTrue(TEXT("The copy can be undone"), GEditor->UndoTransaction());
		TestEqual(TEXT("Undo removes the copy"), Renderers(), BeforeCopy);
		TestTrue(TEXT("The copy can be redone"), GEditor->RedoTransaction());
		TestTrue(TEXT("Redo restores the copy last"), Renderers().Num() == BeforeCopy.Num() + 1 && Renderers().Last() == AppendedCopy);
	});

	It("Renderers of other emitters copy in, lightweight emitters take only what they can run, and refusals change nothing", [this]()
	{
		UNiagaraRendererProperties* AssetRenderer = BaseEmitter->GetLatestEmitterData()->GetRenderers()[0];
		UNiagaraRendererProperties* FromAsset = Api()->CopyRenderer(System.Get(), EmitterHandle, AssetRenderer);
		TestTrue(TEXT("An emitter asset's renderer is copied into the system"), FromAsset != nullptr && FromAsset->GetTypedOuter<UNiagaraSystem>() == System.Get());
		const FNiagaraEmitterHandle LightweightHandle = GEditor->GetEditorSubsystem<UNiagaraEditApiSubsystem>()->Lightweight->AddLightweightEmitter(System.Get());
		const TArray<UNiagaraRendererProperties*> LightweightBefore = Api()->GetRenderers(System.Get(), LightweightHandle);
		UNiagaraRendererProperties* ToLightweight = Api()->CopyRenderer(System.Get(), LightweightHandle, InheritedRenderer);
		TestTrue(TEXT("A sprite is copied to a lightweight emitter"), ToLightweight != nullptr && Api()->GetRenderers(System.Get(), LightweightHandle).Num() == LightweightBefore.Num() + 1);

		UNiagaraRendererProperties* Component = NewObject<UNiagaraComponentRendererProperties>(GetTransientPackage());
		const TArray<UNiagaraRendererProperties*> Before = Renderers();
		const TArray<UNiagaraRendererProperties*> LightweightAfter = Api()->GetRenderers(System.Get(), LightweightHandle);
		const int32 QueueLength = Transactions->GetQueueLength();
		TestRaised(TEXT("Copying a component renderer to a lightweight emitter"), [this, &LightweightHandle, Component]() { Api()->CopyRenderer(System.Get(), LightweightHandle, Component); }, TEXT("cannot be copied"));
		TestRaised(TEXT("A null source"), [this]() { Api()->CopyRenderer(System.Get(), EmitterHandle, nullptr); }, TEXT("null"));
		TestRaised(TEXT("An index past the end"), [this]() { Api()->CopyRenderer(System.Get(), EmitterHandle, InheritedRenderer, 5); }, TEXT("out of range"));
		TestRaised(TEXT("A negative index other than -1"), [this]() { Api()->CopyRenderer(System.Get(), EmitterHandle, InheritedRenderer, -2); }, TEXT("out of range"));
		TestRaised(TEXT("A null system"), [this]() { Api()->CopyRenderer(nullptr, EmitterHandle, InheritedRenderer); }, TEXT("null"));
		TestEqual(TEXT("Refusals record nothing"), Transactions->GetQueueLength(), QueueLength);
		TestEqual(TEXT("Refusals change the standard emitter's renderers not at all"), Renderers(), Before);
		TestEqual(TEXT("Refusals change the lightweight emitter's renderers not at all"), Api()->GetRenderers(System.Get(), LightweightHandle), LightweightAfter);

		const FNiagaraEmitterHandle UnknownHandle(EmitterHandle.GetInstance());
		TestRaised(TEXT("An unknown handle"), [this, &UnknownHandle]() { Api()->CopyRenderer(System.Get(), UnknownHandle, InheritedRenderer); }, UE::Niagara::EditApi::FormatId(UnknownHandle.GetId()));
	});

	It("A copy that opts out of transacting joins the caller's transaction", [this]()
	{
		const int32 QueueLength = Transactions->GetQueueLength();
		UNiagaraRendererProperties* Copy = nullptr;
		{
			const FScopedTransaction Transaction(NSLOCTEXT("NiagaraEditApiRenderersTests", "CopyBatch", "Copy batch"));
			Copy = Api()->CopyRenderer(System.Get(), EmitterHandle, InheritedRenderer, INDEX_NONE, false);
			if (Copy)
			{
				Api()->MoveRenderer(Copy, 0, false);
			}
		}
		TestNotNull(TEXT("The copy is added"), Copy);
		TestEqual(TEXT("Both writes applied"), Renderers(), TArray<UNiagaraRendererProperties*>({ Copy, InheritedRenderer }));
		TestEqual(TEXT("The batch is one undo entry"), Transactions->GetQueueLength(), QueueLength + 1);
		TestTrue(TEXT("Undoing it reverts both"), GEditor->UndoTransaction() && Renderers() == TArray<UNiagaraRendererProperties*>({ InheritedRenderer }));

		// A new transaction would replace the redo entry and keep the queue length, so start from an empty queue.
		Transactions->Reset(NSLOCTEXT("NiagaraEditApiRenderersTests", "UntransactedCopy", "Untransacted copy ready"));
		TestNotNull(TEXT("An untransacted copy still copies"), Api()->CopyRenderer(System.Get(), EmitterHandle, InheritedRenderer, INDEX_NONE, false));
		TestEqual(TEXT("An untransacted copy outside a transaction records nothing"), Transactions->GetQueueLength(), 0);
	});

	It("Removing a renderer clears its custom display name, as deleting it in the stack does", [this]()
	{
		UNiagaraRendererProperties* Sprite = Add(UNiagaraSpriteRendererProperties::StaticClass());
		const UNiagaraEmitterEditorData* EditorData = Cast<UNiagaraEmitterEditorData>(GetEmitterHandle().GetEmitterData()->GetEditorData());
		if (!TestNotNull(TEXT("A renderer is added"), Sprite) || !TestNotNull(TEXT("The emitter has editor data"), EditorData))
		{
			return;
		}
		const FString Key = FNiagaraStackGraphUtilities::StackKeys::GenerateStackRendererEditorDataKey(*Sprite);
		EditorData->GetStackEditorData().SetStackEntryDisplayName(Key, NSLOCTEXT("NiagaraEditApiRenderersTests", "Sparks", "Sparks"));
		Api()->RemoveRenderer(Sprite);
		const FText* DisplayName = EditorData->GetStackEditorData().GetStackEntryDisplayName(Key);
		TestTrue(TEXT("The display name is cleared"), DisplayName == nullptr || DisplayName->IsEmpty());
		GEditor->UndoTransaction();
		DisplayName = EditorData->GetStackEditorData().GetStackEntryDisplayName(Key);
		TestTrue(TEXT("Undo restores the display name"), DisplayName != nullptr && DisplayName->ToString() == TEXT("Sparks"));
	});

	It("Removing a renderer drops its summary view entries, nested ones included, and undo restores them", [this]()
	{
		UNiagaraRendererProperties* Sprite = Add(UNiagaraSpriteRendererProperties::StaticClass());
		const UNiagaraEmitterEditorData* EditorData = Cast<UNiagaraEmitterEditorData>(GetEmitterHandle().GetEmitterData()->GetEditorData());
		UHierarchyRoot* SummaryRoot = EditorData != nullptr ? EditorData->GetSummaryRoot() : nullptr;
		if (!TestNotNull(TEXT("A renderer is added"), Sprite) || !TestNotNull(TEXT("The emitter has a summary view"), SummaryRoot))
		{
			return;
		}
		UNiagaraHierarchyRenderer* TopEntry = SummaryRoot->AddChild<UNiagaraHierarchyRenderer>();
		TopEntry->Initialize(*Sprite);
		UHierarchyCategory* Category = SummaryRoot->AddChild<UHierarchyCategory>();
		UNiagaraHierarchyRenderer* NestedEntry = Category->AddChild<UNiagaraHierarchyRenderer>();
		NestedEntry->Initialize(*Sprite);
		UNiagaraHierarchyRenderer* OtherEntry = Category->AddChild<UNiagaraHierarchyRenderer>();
		OtherEntry->Initialize(*InheritedRenderer);

		Api()->RemoveRenderer(Sprite);
		TestFalse(TEXT("The top-level entry is gone"), SummaryRoot->GetChildren().Contains(TopEntry));
		TestTrue(TEXT("The category stays"), SummaryRoot->GetChildren().Contains(Category));
		TestFalse(TEXT("The nested entry is gone"), Category->GetChildren().Contains(NestedEntry));
		TestTrue(TEXT("Another renderer's entry stays"), Category->GetChildren().Contains(OtherEntry));
		TestTrue(TEXT("The removal can be undone"), GEditor->UndoTransaction());
		TestTrue(TEXT("Undo restores the top-level entry"), SummaryRoot->GetChildren().Contains(TopEntry));
		TestTrue(TEXT("Undo restores the nested entry"), Category->GetChildren().Contains(NestedEntry));
	});

	It("Resetting an inherited renderer replaces it with the parent's settings in place, keeps its display name and note, and undoes in one step", [this]()
	{
		UNiagaraRendererProperties* Sprite = Add(UNiagaraSpriteRendererProperties::StaticClass());
		const UNiagaraEmitterEditorData* EditorData = Cast<UNiagaraEmitterEditorData>(GetEmitterHandle().GetEmitterData()->GetEditorData());
		if (!TestNotNull(TEXT("A renderer is added"), Sprite) || !TestNotNull(TEXT("The emitter has editor data"), EditorData))
		{
			return;
		}
		TestRaised(TEXT("Resetting a renderer the emitter added"), [this, Sprite]() { Api()->ResetRendererToBase(Sprite); }, TEXT("not inherited"));

		UNiagaraRendererProperties* Original = InheritedRenderer;
		const FProperty* SortOrderProperty = UNiagaraRendererProperties::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UNiagaraRendererProperties, SortOrderHint));
		const int32 BaseSortOrder = Original->SortOrderHint;
		const int32 ChangedSortOrder = BaseSortOrder + 5;
		PropertyAccessUtil::SetPropertyValue_Object(SortOrderProperty, Original, SortOrderProperty, &ChangedSortOrder, INDEX_NONE, PropertyAccessUtil::EditorReadOnlyFlags, EPropertyAccessChangeNotifyMode::Default);
		UNiagaraStackEditorData& StackEditorData = EditorData->GetStackEditorData();
		const FString OriginalKey = FNiagaraStackGraphUtilities::StackKeys::GenerateStackRendererEditorDataKey(*Original);
		StackEditorData.SetStackEntryDisplayName(OriginalKey, NSLOCTEXT("NiagaraEditApiRenderersTests", "Sparks", "Sparks"));
		FNiagaraStackNoteData Note;
		Note.MessageHeader = NSLOCTEXT("NiagaraEditApiRenderersTests", "NoteHeader", "Keep this");
		StackEditorData.AddOrReplaceStackNote(OriginalKey, Note);

		const int32 QueueLength = Transactions->GetQueueLength();
		const uint32 RevisionBefore = System->GetInstanceRevision();
		UNiagaraRendererProperties* Replacement = nullptr;
		TestNotRaised(TEXT("Resetting the changed inherited renderer"), [this, Original, &Replacement]() { Replacement = Api()->ResetRendererToBase(Original); });
		if (!TestNotNull(TEXT("The replacement is returned"), Replacement))
		{
			return;
		}
		TestTrue(TEXT("The replacement is a new object"), Replacement != Original);
		TestEqual(TEXT("The replacement takes the original's place"), Renderers(), TArray<UNiagaraRendererProperties*>({ Replacement, Sprite }));
		TestEqual(TEXT("The replacement has the parent's settings"), Replacement->SortOrderHint, BaseSortOrder);
		TestTrue(TEXT("The replacement is still inherited"), UE::Niagara::AssetOperations::HasBaseRenderer(GetEmitterHandle(), Replacement));
		TestEqual(TEXT("The reset is one undo step"), Transactions->GetQueueLength(), QueueLength + 1);
		TestTrue(FString::Printf(TEXT("The reset's title '%s' says what it did"), *LastTransactionTitle()), LastTransactionTitle().Contains(TEXT("Reset renderer to base")));
		TestTrue(TEXT("Running instances are reinitialized"), System->GetInstanceRevision() > RevisionBefore);
		const FString ReplacementKey = FNiagaraStackGraphUtilities::StackKeys::GenerateStackRendererEditorDataKey(*Replacement);
		const FText* DisplayName = StackEditorData.GetStackEntryDisplayName(ReplacementKey);
		TestTrue(TEXT("The replacement keeps the display name"), DisplayName != nullptr && DisplayName->ToString() == TEXT("Sparks"));
		TestTrue(TEXT("The replacement keeps the note"), StackEditorData.HasStackNote(ReplacementKey));

		TestTrue(TEXT("The reset can be undone"), GEditor->UndoTransaction());
		TestEqual(TEXT("Undo restores the original in place"), Renderers(), TArray<UNiagaraRendererProperties*>({ Original, Sprite }));
		TestEqual(TEXT("Undo restores the original's settings"), Original->SortOrderHint, ChangedSortOrder);
		DisplayName = StackEditorData.GetStackEntryDisplayName(OriginalKey);
		TestTrue(TEXT("Undo restores the display name on the original"), DisplayName != nullptr && DisplayName->ToString() == TEXT("Sparks"));
		TestTrue(TEXT("The reset can be redone"), GEditor->RedoTransaction());
		TestEqual(TEXT("Redo puts the replacement back in place"), Renderers(), TArray<UNiagaraRendererProperties*>({ Replacement, Sprite }));
	});

	It("A property write through the property access path reinitializes running instances once and notifies once; interactive changes don't reinitialize", [this]()
	{
		UNiagaraRendererProperties* Sprite = Add(UNiagaraSpriteRendererProperties::StaticClass());
		if (!TestNotNull(TEXT("A renderer is added"), Sprite))
		{
			return;
		}
		int32 NumChanged = 0;
		const FDelegateHandle ChangedHandle = Sprite->OnChanged().AddLambda([&NumChanged]() { ++NumChanged; });
		ON_SCOPE_EXIT
		{
			Sprite->OnChanged().Remove(ChangedHandle);
		};

		const FProperty* SortOrderProperty = UNiagaraRendererProperties::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UNiagaraRendererProperties, SortOrderHint));
		const int32 NewSortOrder = Sprite->SortOrderHint + 3;
		const uint32 RevisionBefore = System->GetInstanceRevision();
		const int32 ChangedBefore = NumChanged;
		// The path set_editor_property and the details panel take.
		PropertyAccessUtil::SetPropertyValue_Object(SortOrderProperty, Sprite, SortOrderProperty, &NewSortOrder, INDEX_NONE, PropertyAccessUtil::EditorReadOnlyFlags, EPropertyAccessChangeNotifyMode::Default);
		TestEqual(TEXT("The value is written"), Sprite->SortOrderHint, NewSortOrder);
		TestEqual(TEXT("Running instances of the system are reinitialized once"), System->GetInstanceRevision(), RevisionBefore + 1);
		TestEqual(TEXT("OnChanged broadcasts once"), NumChanged, ChangedBefore + 1);

		const uint32 RevisionBeforeInteractive = System->GetInstanceRevision();
		FEditPropertyChain PropertyChain;
		PropertyChain.AddHead(const_cast<FProperty*>(SortOrderProperty));
		FPropertyChangedEvent InteractiveEvent(const_cast<FProperty*>(SortOrderProperty), EPropertyChangeType::Interactive);
		FPropertyChangedChainEvent InteractiveChainEvent(PropertyChain, InteractiveEvent);
		Sprite->PostEditChangeChainProperty(InteractiveChainEvent);
		TestEqual(TEXT("An interactive change does not reinitialize"), System->GetInstanceRevision(), RevisionBeforeInteractive);
		FPropertyChangedEvent CombinedInteractiveEvent(const_cast<FProperty*>(SortOrderProperty), EPropertyChangeType::Interactive | EPropertyChangeType::ValueSet);
		FPropertyChangedChainEvent CombinedInteractiveChainEvent(PropertyChain, CombinedInteractiveEvent);
		Sprite->PostEditChangeChainProperty(CombinedInteractiveChainEvent);
		TestEqual(TEXT("An interactive change with other flags does not reinitialize"), System->GetInstanceRevision(), RevisionBeforeInteractive);

		// What Python set_editor_properties sends: PreEditChange and PostEditChange with no property.
		const uint32 RevisionBeforeBatch = System->GetInstanceRevision();
		Sprite->PreEditChange(nullptr);
		Sprite->SortOrderHint = NewSortOrder + 1;
		Sprite->PostEditChange();
		TestEqual(TEXT("A batch write reinitializes once"), System->GetInstanceRevision(), RevisionBeforeBatch + 1);
	});

	It("Undoing a custom cutout edit rebuilds the sprite's cutout geometry from the restored vertices", [this]()
	{
		UNiagaraSpriteRendererProperties* Sprite = Cast<UNiagaraSpriteRendererProperties>(Add(UNiagaraSpriteRendererProperties::StaticClass()));
		if (!TestNotNull(TEXT("A sprite is added"), Sprite))
		{
			return;
		}
		const FProperty* CutoutModeProperty = UNiagaraSpriteRendererProperties::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UNiagaraSpriteRendererProperties, CutoutMode));
		const FProperty* VerticesProperty = UNiagaraSpriteRendererProperties::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UNiagaraSpriteRendererProperties, CutoutCustomVertices));
		const ENiagaraSpriteCutoutMode CustomMode = ENiagaraSpriteCutoutMode::Custom;
		const TArray<FVector2f> SquareVertices = { FVector2f(0.0f, 0.0f), FVector2f(1.0f, 0.0f), FVector2f(1.0f, 1.0f), FVector2f(0.0f, 1.0f) };
		const TArray<FVector2f> DiamondVertices = { FVector2f(0.5f, 0.0f), FVector2f(1.0f, 0.5f), FVector2f(0.5f, 1.0f), FVector2f(0.0f, 0.5f) };
		PropertyAccessUtil::SetPropertyValue_Object(CutoutModeProperty, Sprite, CutoutModeProperty, &CustomMode, INDEX_NONE, PropertyAccessUtil::EditorReadOnlyFlags, EPropertyAccessChangeNotifyMode::Default);
		PropertyAccessUtil::SetPropertyValue_Object(VerticesProperty, Sprite, VerticesProperty, &SquareVertices, INDEX_NONE, PropertyAccessUtil::EditorReadOnlyFlags, EPropertyAccessChangeNotifyMode::Default);
		const TArray<FVector2f> SquareGeometry = Sprite->GetCutoutData();
		if (!TestTrue(TEXT("The square builds cutout geometry"), SquareGeometry.Num() > 0))
		{
			return;
		}
		{
			FScopedTransaction Transaction(NSLOCTEXT("NiagaraEditApiRenderersTests", "Diamond", "Diamond cutout"));
			Sprite->Modify();
			PropertyAccessUtil::SetPropertyValue_Object(VerticesProperty, Sprite, VerticesProperty, &DiamondVertices, INDEX_NONE, PropertyAccessUtil::EditorReadOnlyFlags, EPropertyAccessChangeNotifyMode::Default);
		}
		TestTrue(TEXT("The diamond changes the geometry"), Sprite->GetCutoutData() != SquareGeometry);
		TestTrue(TEXT("The diamond can be undone"), GEditor->UndoTransaction());
		TestEqual(TEXT("Undo restores the square's vertices"), Sprite->CutoutCustomVertices, SquareVertices);
		TestTrue(TEXT("Undo rebuilds the square's geometry"), Sprite->GetCutoutData() == SquareGeometry);
	});

	It("A batch write only reinitializes, leaving state a named property's handler would rebuild as written", [this]()
	{
		UNiagaraSpriteRendererProperties* Sprite = Cast<UNiagaraSpriteRendererProperties>(Add(UNiagaraSpriteRendererProperties::StaticClass()));
		UNiagaraMeshRendererProperties* Mesh = Cast<UNiagaraMeshRendererProperties>(Add(UNiagaraMeshRendererProperties::StaticClass()));
		UStaticMesh* FlipbookMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
		if (!TestNotNull(TEXT("A sprite is added"), Sprite) || !TestNotNull(TEXT("A mesh is added"), Mesh) || !TestNotNull(TEXT("The flipbook mesh loads"), FlipbookMesh))
		{
			return;
		}

		// What Python set_editor_properties sends: PreEditChange and PostEditChange with no property.
		const TArray<FVector2f> TriangleVertices = { FVector2f(0.0f, 0.0f), FVector2f(1.0f, 0.0f), FVector2f(0.5f, 1.0f) };
		Sprite->PreEditChange(nullptr);
		Sprite->CutoutMode = ENiagaraSpriteCutoutMode::Custom;
		Sprite->BoundingMode = BVC_FourVertices;
		Sprite->CutoutCustomVertices = TriangleVertices;
		Sprite->PostEditChange();
		TestEqual(TEXT("Supplied custom vertices are kept"), Sprite->CutoutCustomVertices, TriangleVertices);

		Mesh->bEnableMeshFlipbook = true;
		Mesh->FirstFlipbookFrame = FlipbookMesh;
		Mesh->NumFlipbookFrames = 1;
		Mesh->Meshes = { FNiagaraMeshRendererMeshProperties() };
		Mesh->Meshes[0].Mesh = FlipbookMesh;
		Mesh->Meshes[0].Scale = FVector(2.0);
		const uint32 RevisionBefore = System->GetInstanceRevision();
		Mesh->PreEditChange(nullptr);
		Mesh->SortOrderHint += 1;
		Mesh->PostEditChange();
		TestTrue(TEXT("An unrelated write keeps a flipbook slot's settings"), Mesh->Meshes.Num() == 1 && Mesh->Meshes[0].Scale.Equals(FVector(2.0)));
		TestEqual(TEXT("The write reinitializes once"), System->GetInstanceRevision(), RevisionBefore + 1);
	});

	It("A simulation stage removed by redo no longer updates its emitter's change id from its script's parameters", [this]()
	{
		UNiagaraEmitter* Emitter = GetEmitterHandle().GetInstance().Emitter;
		const FGuid EmitterVersion = GetEmitterHandle().GetInstance().Version;
		UNiagaraSimulationStageBase* Stage = UE::Niagara::AssetOperations::AddSimulationStage(GetEmitterHandle().GetInstance(), UNiagaraSimulationStageGeneric::StaticClass());
		if (!TestNotNull(TEXT("A simulation stage is added"), Stage))
		{
			return;
		}

		const TFunction<bool()> ScriptChangeChangesEmitterId = [Stage, Emitter]()
		{
			const FGuid ChangeIdBefore = Emitter->GetChangeId();
			Stage->Script->RapidIterationParameters.PostGenericEditChange();
			return Emitter->GetChangeId() != ChangeIdBefore;
		};
		TestTrue(TEXT("An added stage's script changes the emitter's change id"), ScriptChangeChangesEmitterId());
		{
			FScopedTransaction Transaction(NSLOCTEXT("NiagaraEditApiRenderersTests", "RemoveStage", "Remove stage"));
			Emitter->RemoveSimulationStage(Stage, EmitterVersion);
		}
		TestTrue(TEXT("The removal can be undone"), GEditor->UndoTransaction());
		TestTrue(TEXT("The restored stage's script changes the emitter's change id"), ScriptChangeChangesEmitterId());
		TestTrue(TEXT("The removal can be redone"), GEditor->RedoTransaction());
		TestFalse(TEXT("The removed stage's script leaves the emitter's change id alone"), ScriptChangeChangesEmitterId());
	});

	It("Undoing and redoing an add, a move and a removal reinitializes running instances with no editor open", [this]()
	{
		UNiagaraRendererProperties* Sprite = Add(UNiagaraSpriteRendererProperties::StaticClass());
		if (!TestNotNull(TEXT("A renderer is added"), Sprite))
		{
			return;
		}
		const TFunction<void(const TCHAR*)> TestUndoRedoReinitializes = [this](const TCHAR* What)
		{
			const uint32 RevisionBeforeUndo = System->GetInstanceRevision();
			TestTrue(FString::Printf(TEXT("%s can be undone"), What), GEditor->UndoTransaction());
			TestTrue(FString::Printf(TEXT("Undoing %s reinitializes running instances"), What), System->GetInstanceRevision() > RevisionBeforeUndo);
			const uint32 RevisionBeforeRedo = System->GetInstanceRevision();
			TestTrue(FString::Printf(TEXT("%s can be redone"), What), GEditor->RedoTransaction());
			TestTrue(FString::Printf(TEXT("Redoing %s reinitializes running instances"), What), System->GetInstanceRevision() > RevisionBeforeRedo);
		};
		TestUndoRedoReinitializes(TEXT("the add"));
		Api()->MoveRenderer(Sprite, 0);
		TestUndoRedoReinitializes(TEXT("the move"));
		TestEqual(TEXT("Redo restores the moved order"), Renderers(), TArray<UNiagaraRendererProperties*>({ Sprite, InheritedRenderer }));
		Api()->RemoveRenderer(Sprite);
		TestUndoRedoReinitializes(TEXT("the removal"));
		TestEqual(TEXT("Redo removes it again"), Renderers(), TArray<UNiagaraRendererProperties*>({ InheritedRenderer }));
	});

	It("A renderer restored by undoing its removal still updates its emitter's change id when edited", [this]()
	{
		UNiagaraRendererProperties* Sprite = Add(UNiagaraSpriteRendererProperties::StaticClass());
		if (!TestNotNull(TEXT("A renderer is added"), Sprite))
		{
			return;
		}
		const UNiagaraEmitter* Emitter = GetEmitterHandle().GetInstance().Emitter;
		const FProperty* SortOrderProperty = UNiagaraRendererProperties::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UNiagaraRendererProperties, SortOrderHint));
		const TFunction<bool()> EditChangesEmitterId = [Sprite, Emitter, SortOrderProperty]()
		{
			const FGuid ChangeIdBefore = Emitter->GetChangeId();
			const int32 NewSortOrder = Sprite->SortOrderHint + 1;
			PropertyAccessUtil::SetPropertyValue_Object(SortOrderProperty, Sprite, SortOrderProperty, &NewSortOrder, INDEX_NONE, PropertyAccessUtil::EditorReadOnlyFlags, EPropertyAccessChangeNotifyMode::Default);
			return Emitter->GetChangeId() != ChangeIdBefore;
		};
		TestTrue(TEXT("Editing an added renderer changes the emitter's change id"), EditChangesEmitterId());
		Api()->RemoveRenderer(Sprite);
		TestTrue(TEXT("The removal can be undone"), GEditor->UndoTransaction());
		TestEqual(TEXT("Undo restores the renderer"), Renderers(), TArray<UNiagaraRendererProperties*>({ InheritedRenderer, Sprite }));
		TestTrue(TEXT("Editing the restored renderer changes the emitter's change id"), EditChangesEmitterId());
		TestTrue(TEXT("The removal can be redone"), GEditor->RedoTransaction());
		TestEqual(TEXT("Redo removes the renderer"), Renderers(), TArray<UNiagaraRendererProperties*>({ InheritedRenderer }));
		TestFalse(TEXT("Editing the removed renderer leaves the emitter's change id alone"), EditChangesEmitterId());
	});

	It("Undoing and redoing a renderer property write reinitializes running instances against the restored value", [this]()
	{
		UNiagaraRendererProperties* Sprite = Add(UNiagaraSpriteRendererProperties::StaticClass());
		if (!TestNotNull(TEXT("A renderer is added"), Sprite))
		{
			return;
		}
		const FProperty* SortOrderProperty = UNiagaraRendererProperties::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UNiagaraRendererProperties, SortOrderHint));
		const int32 OriginalSortOrder = Sprite->SortOrderHint;
		const int32 NewSortOrder = OriginalSortOrder + 5;
		{
			const FScopedTransaction Transaction(NSLOCTEXT("NiagaraEditApiRenderersTests", "SetSortOrder", "Set sort order"));
			PropertyAccessUtil::SetPropertyValue_Object(SortOrderProperty, Sprite, SortOrderProperty, &NewSortOrder, INDEX_NONE, PropertyAccessUtil::EditorReadOnlyFlags, EPropertyAccessChangeNotifyMode::Default);
		}
		const uint32 RevisionBeforeUndo = System->GetInstanceRevision();
		TestTrue(TEXT("The write can be undone"), GEditor->UndoTransaction());
		TestEqual(TEXT("Undo restores the value"), Sprite->SortOrderHint, OriginalSortOrder);
		TestTrue(TEXT("Undo reinitializes running instances"), System->GetInstanceRevision() > RevisionBeforeUndo);
		const uint32 RevisionBeforeRedo = System->GetInstanceRevision();
		TestTrue(TEXT("The write can be redone"), GEditor->RedoTransaction());
		TestEqual(TEXT("Redo reapplies the value"), Sprite->SortOrderHint, NewSortOrder);
		TestTrue(TEXT("Redo reinitializes running instances"), System->GetInstanceRevision() > RevisionBeforeRedo);
	});

	It("Lightweight renderer property writes reinitialize their system", [this]()
	{
		const FNiagaraEmitterHandle LightweightHandle = GEditor->GetEditorSubsystem<UNiagaraEditApiSubsystem>()->Lightweight->AddLightweightEmitter(System.Get());
		UNiagaraRendererProperties* Sprite = Api()->AddRenderer(System.Get(), LightweightHandle, UNiagaraSpriteRendererProperties::StaticClass());
		if (!TestNotNull(TEXT("A lightweight renderer is added"), Sprite))
		{
			return;
		}
		const FProperty* SortOrderProperty = UNiagaraRendererProperties::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UNiagaraRendererProperties, SortOrderHint));
		const int32 NewSortOrder = Sprite->SortOrderHint + 1;
		const uint32 RevisionBefore = System->GetInstanceRevision();
		PropertyAccessUtil::SetPropertyValue_Object(SortOrderProperty, Sprite, SortOrderProperty, &NewSortOrder, INDEX_NONE, PropertyAccessUtil::EditorReadOnlyFlags, EPropertyAccessChangeNotifyMode::Default);
		TestEqual(TEXT("The lightweight emitter's system is reinitialized"), System->GetInstanceRevision(), RevisionBefore + 1);
	});

	It("The subsystem's renderers area is Python callable only, and every write can join a caller's transaction", [this]()
	{
		static const FName NAME_PythonCallable(TEXT("PythonCallable"));
		static const FName NAME_AICallable(TEXT("AICallable"));
		static const FName NAME_ShouldTransact(TEXT("bShouldTransact"));
		static const FName NAME_PythonType(TEXT("PythonType"));
		TestNotNull(TEXT("The subsystem holds the area"), Api());
		TestTrue(TEXT("Renderer classes are Python types"), UNiagaraRendererProperties::StaticClass()->HasMetaData(NAME_PythonType));
		TestFalse(TEXT("Renderer classes are not Blueprint types"), UNiagaraRendererProperties::StaticClass()->GetBoolMetaData(TEXT("BlueprintType")));
		int32 NumFunctions = 0;
		for (TFieldIterator<UFunction> FunctionIt(UNiagaraEditApiRenderers::StaticClass(), EFieldIteratorFlags::ExcludeSuper); FunctionIt; ++FunctionIt)
		{
			const UFunction* Function = *FunctionIt;
			++NumFunctions;
			TestTrue(FString::Printf(TEXT("%s is PythonCallable"), *Function->GetName()), Function->HasMetaData(NAME_PythonCallable));
			TestFalse(FString::Printf(TEXT("%s is not BlueprintCallable"), *Function->GetName()), Function->HasAnyFunctionFlags(FUNC_BlueprintCallable));
			TestFalse(FString::Printf(TEXT("%s is not AICallable"), *Function->GetName()), Function->HasMetaData(NAME_AICallable));
			if (!Function->HasAnyFunctionFlags(FUNC_Const))
			{
				TestNotNull(FString::Printf(TEXT("%s takes bShouldTransact"), *Function->GetName()), Function->FindPropertyByName(NAME_ShouldTransact));
			}
		}
		TestEqual(TEXT("The area exposes its ten calls"), NumFunctions, 10);
		TestTrue(TEXT("Ribbon shape vertices are Python types"), FNiagaraRibbonShapeCustomVertex::StaticStruct()->HasMetaData(NAME_PythonType));
	});

	It("Writing a ribbon's custom shape regenerates normals and V while auto generation is on, and undo restores the written values", [this]()
	{
		UNiagaraRibbonRendererProperties* Ribbon = Cast<UNiagaraRibbonRendererProperties>(Add(UNiagaraRibbonRendererProperties::StaticClass()));
		if (!TestNotNull(TEXT("The ribbon is added"), Ribbon))
		{
			return;
		}
		const FName NAME_CustomVertices = GET_MEMBER_NAME_CHECKED(UNiagaraRibbonRendererProperties, CustomVertices);
		WriteRibbonProperty(*Ribbon, NAME_CustomVertices, [Ribbon]() { Ribbon->CustomVertices = MakeDiamondShape(); });
		TestTrue(TEXT("With auto generation off the vertices are kept as written"), Ribbon->CustomVertices[1].Normal.IsZero() && HasTextureV(*Ribbon, { 0.7f, 0.7f, 0.7f, 0.7f }));

		WriteRibbonProperty(*Ribbon, GET_MEMBER_NAME_CHECKED(UNiagaraRibbonRendererProperties, bAutoGenerateCustomNormals), [Ribbon]() { Ribbon->bAutoGenerateCustomNormals = 1; });
		TestTrue(TEXT("Turning auto normals on generates them"), Ribbon->CustomVertices[1].Normal.Equals(FVector2f(0.0f, 1.0f)));
		TestTrue(TEXT("Auto normals leave V as written"), HasTextureV(*Ribbon, { 0.7f, 0.7f, 0.7f, 0.7f }));

		WriteRibbonProperty(*Ribbon, NAME_CustomVertices, [Ribbon]() { FNiagaraRibbonShapeCustomVertex Inserted; Inserted.Position = FVector2f(2.0f, 2.0f); Ribbon->CustomVertices.Insert(Inserted, 1); });
		TestTrue(TEXT("An inserted vertex gets a generated normal"), Ribbon->CustomVertices[1].Normal.Equals(FVector2f(UE_INV_SQRT_2, UE_INV_SQRT_2), 1e-4f));
		WriteRibbonProperty(*Ribbon, NAME_CustomVertices, [Ribbon]() { Ribbon->CustomVertices.RemoveAt(1); });

		{
			const FScopedTransaction Transaction(NSLOCTEXT("NiagaraEditApiRenderersTests", "AutoV", "Turn on auto V"));
			WriteRibbonProperty(*Ribbon, GET_MEMBER_NAME_CHECKED(UNiagaraRibbonRendererProperties, bAutoGenerateCustomTextureV), [Ribbon]() { Ribbon->bAutoGenerateCustomTextureV = 1; });
		}
		TestTrue(TEXT("Turning auto V on generates it along the closed cross-section"), HasTextureV(*Ribbon, { 0.0f, 0.25f, 0.5f, 0.75f }));
		TestTrue(TEXT("Turning auto V on can be undone"), GEditor->UndoTransaction());
		TestTrue(TEXT("Undo restores the flag and the written V"), !Ribbon->bAutoGenerateCustomTextureV && HasTextureV(*Ribbon, { 0.7f, 0.7f, 0.7f, 0.7f }));
		TestTrue(TEXT("Turning auto V on can be redone"), GEditor->RedoTransaction());
		TestTrue(TEXT("Redo restores the generated V"), Ribbon->bAutoGenerateCustomTextureV && HasTextureV(*Ribbon, { 0.0f, 0.25f, 0.5f, 0.75f }));

		WriteRibbonProperty(*Ribbon, GET_MEMBER_NAME_CHECKED(UNiagaraRibbonRendererProperties, bCustomShapeClosed), [Ribbon]() { Ribbon->bCustomShapeClosed = 0; });
		TestTrue(TEXT("Opening the shape regenerates V along the open strip"), HasTextureV(*Ribbon, { 0.0f, 1.0f / 3.0f, 2.0f / 3.0f, 1.0f }));
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
