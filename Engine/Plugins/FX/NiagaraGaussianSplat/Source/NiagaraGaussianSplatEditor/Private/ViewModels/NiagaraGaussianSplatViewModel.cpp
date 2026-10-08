// Copyright Epic Games, Inc. All Rights Reserved.

#include "ViewModels/NiagaraGaussianSplatViewModel.h"

#include "Toolkit/NiagaraGaussianSplatToolkit.h"
#include "NiagaraComponent.h"
#include "GaussianSplat.h"
#include "NiagaraGaussianSplatSettings.h"
#include "NiagaraDataInterfaceGaussianSplatReader.h"
#include "GaussianSplatComponent.h"

#define LOCTEXT_NAMESPACE "NiagaraGaussianSplatViewModel"

namespace NiagaraGaussianSplatViewModelPrivate
{
	static const FName NAME_DebugEnabled("DebugEnabled");
	static const FName NAME_DebugIndexStart("DebugIndexStart");
	static const FName NAME_DebugIndexEnd("DebugIndexEnd");
	static const FName NAME_ShowDebugOnly("ShowDebugOnly");
}

FNiagaraGaussianSplatViewModel::FNiagaraGaussianSplatViewModel()
{
}

FNiagaraGaussianSplatViewModel::~FNiagaraGaussianSplatViewModel()
{
	IConsoleManager::Get().UnregisterConsoleVariableSink_Handle(UpdateComponentVisibilitySinkHandle);
}

void FNiagaraGaussianSplatViewModel::Initialize(FNiagaraGaussianSplatToolkit* EditorToolkit, UGaussianSplat* Asset)
{
	WeakEditorToolkit = StaticCastWeakPtr<FNiagaraGaussianSplatToolkit>(EditorToolkit->AsWeak());
	WeakAsset = Asset;

	SetupPreviewComponent();
	UpdateComponentVisibilitySinkHandle = IConsoleManager::Get().RegisterConsoleVariableSink_Handle(
		FConsoleCommandDelegate::CreateSP(this, &FNiagaraGaussianSplatViewModel::UpdateComponentVisibility)
	);
	UpdateComponentVisibility();
}

void FNiagaraGaussianSplatViewModel::SetupPreviewComponent()
{
	using namespace NiagaraGaussianSplatViewModelPrivate;

	UGaussianSplat* Asset = WeakAsset.Get();
	if (Asset == nullptr)
	{
		return;
	}

	const UNiagaraGaussianSplatSettings* Settings = GetDefault<UNiagaraGaussianSplatSettings>();
	UNiagaraSystem* System = Cast<UNiagaraSystem>(Settings->DefaultViewerSystem.LoadSynchronous());
	if (System == nullptr)
	{
		return;
	}

	UNiagaraComponent* NiagaraComponent = NewObject<UNiagaraComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	NiagaraComponent->bVisibleInRayTracing = 0;
	NiagaraComponent->CastShadow = 0;
	NiagaraComponent->bCastDynamicShadow = 0;
	NiagaraComponent->SetAllowScalability(false);
	NiagaraComponent->SetAsset(System);
	NiagaraComponent->SetRelativeLocation(FVector::ZeroVector);

	UNiagaraDataInterfaceGaussianSplatReader::SetGaussianSplat(NiagaraComponent, Settings->DefaultViewerSplatParameterName, Asset);

	WeakNiagaraComponent = NiagaraComponent;

	UGaussianSplatComponent* GaussianSplatComponent = NewObject<UGaussianSplatComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	GaussianSplatComponent->Asset = Asset;
	WeakGaussianSplatComponent = GaussianSplatComponent;
}

FText FNiagaraGaussianSplatViewModel::GetAssetName() const
{
	UGaussianSplat* Asset = WeakAsset.Get();
	return Asset ? FText::FromName(Asset->GetFName()) : FText();
}

uint64 FNiagaraGaussianSplatViewModel::GetAssetRawMemoryUsage() const
{
	UGaussianSplat* Asset = WeakAsset.Get();
	return Asset ? Asset->GetRawMemoryUsage() : 0;
}

uint64 FNiagaraGaussianSplatViewModel::GetAssetRuntimeMemoryUsage() const
{
	UGaussianSplat* Asset = WeakAsset.Get();
	return Asset ? Asset->GetRuntimeMemoryUsage() : 0;
}

int32 FNiagaraGaussianSplatViewModel::GetNumberOfSplats() const
{
	UGaussianSplat* Asset = WeakAsset.Get();
	return Asset ? Asset->GetNumSplats() : 0;
}

int32 FNiagaraGaussianSplatViewModel::GetSHDegree() const
{
	UGaussianSplat* Asset = WeakAsset.Get();
	return Asset ? Asset->GetSHDegree() : 0;
}

FBox3f FNiagaraGaussianSplatViewModel::GetBounds() const
{
	UGaussianSplat* Asset = WeakAsset.Get();
	return Asset ? Asset->GetBounds() : FBox3f();
}

bool FNiagaraGaussianSplatViewModel::IsDebugEnabled() const
{
	using namespace NiagaraGaussianSplatViewModelPrivate;

	bool bValue = false;
	if (UNiagaraComponent* NiagaraComponent = WeakNiagaraComponent.Get())
	{
		bool bDummy;
		bValue = NiagaraComponent->GetVariableBool(NAME_DebugEnabled, bDummy);
	}
	return bValue;
}

void FNiagaraGaussianSplatViewModel::SetDebugEnabled(bool bEnabled)
{
	using namespace NiagaraGaussianSplatViewModelPrivate;

	if (UNiagaraComponent* NiagaraComponent = WeakNiagaraComponent.Get())
	{
		NiagaraComponent->SetVariableBool(NAME_DebugEnabled, bEnabled);
	}
}

bool FNiagaraGaussianSplatViewModel::IsShowDebugOnly() const
{
	using namespace NiagaraGaussianSplatViewModelPrivate;

	bool bValue = false;
	if (UNiagaraComponent* NiagaraComponent = WeakNiagaraComponent.Get())
	{
		bool bDummy;
		bValue = NiagaraComponent->GetVariableBool(NAME_ShowDebugOnly, bDummy);
	}
	return bValue;
}

void FNiagaraGaussianSplatViewModel::SetShowDebugOnly(bool bEnabled)
{
	using namespace NiagaraGaussianSplatViewModelPrivate;

	if (UNiagaraComponent* NiagaraComponent = WeakNiagaraComponent.Get())
	{
		NiagaraComponent->SetVariableBool(NAME_ShowDebugOnly, bEnabled);
	}
}

int32 FNiagaraGaussianSplatViewModel::GetDebugMaxIndex() const
{
	return FMath::Max(0, GetNumberOfSplats() - 1);
}

int32 FNiagaraGaussianSplatViewModel::GetDebugIndexStartIndex() const
{
	using namespace NiagaraGaussianSplatViewModelPrivate;

	int32 Value = 0;
	if (UNiagaraComponent* NiagaraComponent = WeakNiagaraComponent.Get())
	{
		bool Dummy;
		Value = NiagaraComponent->GetVariableInt(NAME_DebugIndexStart, Dummy);
	}
	return Value;
}

void FNiagaraGaussianSplatViewModel::SetDebugIndexStartIndex(int32 Value)
{
	using namespace NiagaraGaussianSplatViewModelPrivate;

	if (UNiagaraComponent* NiagaraComponent = WeakNiagaraComponent.Get())
	{
		NiagaraComponent->SetVariableInt(NAME_DebugIndexStart, Value);
	}
}

int32 FNiagaraGaussianSplatViewModel::GetDebugIndexEndIndex() const
{
	using namespace NiagaraGaussianSplatViewModelPrivate;

	int32 Value = 0;
	if (UNiagaraComponent* NiagaraComponent = WeakNiagaraComponent.Get())
	{
		bool Dummy;
		Value = NiagaraComponent->GetVariableInt(NAME_DebugIndexEnd, Dummy);
	}
	return Value;
}

void FNiagaraGaussianSplatViewModel::SetDebugIndexEndIndex(int32 Value)
{
	using namespace NiagaraGaussianSplatViewModelPrivate;

	if (UNiagaraComponent* NiagaraComponent = WeakNiagaraComponent.Get())
	{
		NiagaraComponent->SetVariableInt(NAME_DebugIndexEnd, Value);
	}
}

int32 FNiagaraGaussianSplatViewModel::GetMaxSHDegree() const
{
	using namespace NiagaraGaussianSplatViewModelPrivate;

	int32 Value = GaussianSplatCommon::MaxSupportedSHDegree;
	if (UNiagaraComponent* NiagaraComponent = WeakNiagaraComponent.Get())
	{
		const UNiagaraGaussianSplatSettings* Settings = GetDefault<UNiagaraGaussianSplatSettings>();
		Value = UNiagaraDataInterfaceGaussianSplatReader::GetGaussianSplatMaxSHDegree(NiagaraComponent, Settings->DefaultViewerSplatParameterName).Get(GaussianSplatCommon::MaxSupportedSHDegree);
	}
	return Value;
}

void FNiagaraGaussianSplatViewModel::SetMaxSHDegree(int32 Value)
{
	using namespace NiagaraGaussianSplatViewModelPrivate;

	if (UNiagaraComponent* NiagaraComponent = WeakNiagaraComponent.Get())
	{
		const UNiagaraGaussianSplatSettings* Settings = GetDefault<UNiagaraGaussianSplatSettings>();
		UNiagaraDataInterfaceGaussianSplatReader::SetGaussianSplatMaxSHDegree(NiagaraComponent, Settings->DefaultViewerSplatParameterName, Value);
	}
}

bool FNiagaraGaussianSplatViewModel::IsUseQuantizedFormat() const
{
	UGaussianSplat* Asset = WeakAsset.Get();
	return Asset ? Asset->GetUseQuantizedFormat() : false;
}

void FNiagaraGaussianSplatViewModel::SetUseQuantizedFormat(bool bValue)
{
	UGaussianSplat* Asset = WeakAsset.Get();
	if (Asset)
	{
		Asset->SetUseQuantizedFormat(bValue);
	}
}

void FNiagaraGaussianSplatViewModel::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(WeakAsset);
	Collector.AddReferencedObject(WeakNiagaraComponent);
	Collector.AddReferencedObject(WeakGaussianSplatComponent);
}

FString FNiagaraGaussianSplatViewModel::GetReferencerName() const
{
	return "FNiagaraGaussianSplatViewModel";
}

void FNiagaraGaussianSplatViewModel::UpdateComponentVisibility()
{
	const bool bEnabled = GaussianSplat::IsEnabled();

	if (UGaussianSplatComponent* GaussianSplatComponent = WeakGaussianSplatComponent.Get())
	{
		GaussianSplatComponent->SetVisibility(bEnabled);
	}

	if (UNiagaraComponent* NiagaraComponent = WeakNiagaraComponent.Get())
	{
		NiagaraComponent->SetAutoActivate(!bEnabled);
		if (bEnabled)
		{
			NiagaraComponent->DeactivateImmediate();
		}
		else
		{
			NiagaraComponent->Activate(true);
		}
		NiagaraComponent->SetVisibility(!bEnabled);
	}
}

#undef LOCTEXT_NAMESPACE
