// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetasoundEditorNodeClassList.h"

#include "Algo/Transform.h"
#include "Containers/Ticker.h"
#include "HAL/PlatformTime.h"
#include "IMetasoundEngineModule.h"
#include "MetasoundAssetKey.h"
#include "MetasoundAssetManager.h"
#include "MetasoundAssetSubsystem.h"
#include "MetasoundEditorNodeClassTypes.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendQuery.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundFrontendSearchEngine.h"
#include "Modules/ModuleManager.h"
#include "Templates/SharedPointer.h"
#include "UObject/StrongObjectPtr.h"

namespace Metasound::Editor::NodeClass::Private
{
	static TArray<Metasound::Frontend::FMetaSoundClassInfo> GetNodeClasses()
	{
		using namespace Metasound::Frontend;

		// Already carries search text, pins and access flags, unloaded assets included.
		return ISearchEngine::Get().FindAllClasses(
			ISearchEngine::EResultVersion::Highest, /*bIncludeUnloadedAssets*/ true);
	}

	/** Requests the asset-tag sweep that lists asset MetaSounds. False until it settles; call again. */
	static bool TryPrimeNodeClasses()
	{
		using namespace Metasound::Engine;

		FModuleManager::GetModuleChecked<IMetasoundEngineModule>("MetasoundEngine").PrimeAssetManager();

		// The sweep waits on the scan, then loads assets with outdated tags; either pending leaves the
		// listing short.
		const FMetaSoundAssetManager& AssetManager = FMetaSoundAssetManager::GetChecked();
		return AssetManager.IsInitialAssetScanComplete()
			&& AssetManager.GetActiveAsyncLoadRequestCount() == 0;
	}

	static FTopLevelAssetPath FindAssetPathForClass(const Metasound::Frontend::FNodeClassRegistryKey& Key)
	{
		if (!FMetaSoundAssetKey::IsValidType(Key.Type))
		{
			return FTopLevelAssetPath();
		}

		// MetasoundEngine installs the manager before any caller here.
		return Metasound::Frontend::IMetaSoundAssetManager::GetChecked().FindAssetPath(FMetaSoundAssetKey(Key));
	}

	/** Declared label, else the asset name (asset classes declare none), else empty. */
	static FString GetClassDisplayName(const Metasound::Frontend::FMetaSoundClassInfo& ClassInfo)
	{
		FString Declared = ClassInfo.InterfaceInfo.SearchInfo.ClassDisplayName.ToString();
		if (!Declared.IsEmpty())
		{
			return Declared;
		}

		// IsValid, not an empty test: GetAssetName on a null path renders "None".
		const FTopLevelAssetPath Path = FindAssetPathForClass(ClassInfo.ToRegistryKey());
		return Path.IsValid() ? Path.GetAssetName().ToString() : FString();
	}

	static bool IsAddableClassType(EMetasoundFrontendClassType ClassType)
	{
		return ClassType == EMetasoundFrontendClassType::External
			|| ClassType == EMetasoundFrontendClassType::Graph;
	}

	static FMetaSoundNodeClassInfo MakeNodeClassInfo(const Metasound::Frontend::FMetaSoundClassInfo& Info)
	{
		const FMetaSoundClassSearchInfo& Search = Info.InterfaceInfo.SearchInfo;
		auto ToString = [](const FText& Text) { return Text.ToString(); };
		auto ToTypeName = [](const FMetaSoundClassVertexInfo& Vertex) { return Vertex.TypeName; };

		FMetaSoundNodeClassInfo NodeClass;
		NodeClass.ClassName = Info.ClassName;
		NodeClass.MajorVersion = Info.Version.Major;
		NodeClass.MinorVersion = Info.Version.Minor;
		NodeClass.DisplayName = GetClassDisplayName(Info);
		NodeClass.Description = Search.ClassDescription.ToString();
		Algo::Transform(Search.Hierarchy, NodeClass.Category, ToString);
		Algo::Transform(Search.Keywords, NodeClass.Keywords, ToString);
		Algo::Transform(Info.InterfaceInfo.Inputs, NodeClass.InputTypeNames, ToTypeName);
		Algo::Transform(Info.InterfaceInfo.Outputs, NodeClass.OutputTypeNames, ToTypeName);
		NodeClass.bIsAddable = IsAddable(Info);
		return NodeClass;
	}

	static TArray<FMetaSoundNodeClassInfo> ListNodeClasses()
	{
		using namespace Metasound::Frontend;

		TArray<FMetaSoundClassInfo> Classes = GetNodeClasses();
		Classes.Sort([](const FMetaSoundClassInfo& A, const FMetaSoundClassInfo& B)
		{
			if (A.ClassName.Namespace != B.ClassName.Namespace)
			{
				return A.ClassName.Namespace.LexicalLess(B.ClassName.Namespace);
			}
			if (A.ClassName.Name != B.ClassName.Name)
			{
				return A.ClassName.Name.LexicalLess(B.ClassName.Name);
			}
			if (A.ClassName.Variant != B.ClassName.Variant)
			{
				return A.ClassName.Variant.LexicalLess(B.ClassName.Variant);
			}
			return A.Version < B.Version;
		});

		TArray<FMetaSoundNodeClassInfo> NodeClasses;
		NodeClasses.Reserve(Classes.Num());
		for (int32 Index = 0; Index < Classes.Num(); ++Index)
		{
			const FMetaSoundClassInfo& Info = Classes[Index];
			const bool bIsHighestVersion = Index + 1 == Classes.Num() || Classes[Index + 1].ClassName != Info.ClassName;
			if (bIsHighestVersion && IsNodeClassOffered(Info.AccessFlags))
			{
				NodeClasses.Add(MakeNodeClassInfo(Info));
			}
		}
		return NodeClasses;
	}

	/**
	 * Waits for the class listing on the ticker, then lists. Blocking would stall the asset scan,
	 * which advances on tick.
	 */
	class FNodeClassListing : public TSharedFromThis<FNodeClassListing>
	{
	public:
		static constexpr double TimeoutSeconds = 10.0;

		explicit FNodeClassListing(FFinishListing&& InFinish)
			: Finish(MoveTemp(InFinish))
			, Result(NewObject<UMetaSoundNodeClassListAsyncResult>())
			, StartTime(FPlatformTime::Seconds())
		{
		}

		static UMetaSoundNodeClassListAsyncResult* Start(FFinishListing&& Finish)
		{
			// Completes before return when ready, for synchronous scripts.
			if (TryPrimeNodeClasses())
			{
				UMetaSoundNodeClassListAsyncResult* Ready = NewObject<UMetaSoundNodeClassListAsyncResult>();
				Ready->SetValue(FinishListing(Finish));
				return Ready;
			}
			return MakeShared<FNodeClassListing>(MoveTemp(Finish))->Begin().Get();
		}

	private:
		static TArray<FMetaSoundNodeClassInfo> FinishListing(const FFinishListing& Finish)
		{
			return Finish ? Finish(ListNodeClasses()) : ListNodeClasses();
		}

		TStrongObjectPtr<UMetaSoundNodeClassListAsyncResult> Begin()
		{
			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
				[This = AsShared().ToSharedPtr()](float) mutable -> bool
				{
					const bool bContinue = This->OnTick();
					if (!bContinue)
					{
						This.Reset();
					}
					return bContinue;
				}));
			return Result;
		}

		/** True to keep waiting. */
		bool OnTick()
		{
			// Resolved even when canceled; nothing else will.
			if (Result->IsCanceled())
			{
				Result->SetError(TEXT("Canceled."));
				return false;
			}

			// Idempotent, so re-priming each tick costs nothing once the request is in.
			if (!TryPrimeNodeClasses())
			{
				if (FPlatformTime::Seconds() - StartTime > TimeoutSeconds)
				{
					Result->SetError(TEXT("Timed out waiting for the MetaSound asset scan."));
					return false;
				}
				return true;
			}

			Result->SetValue(FinishListing(Finish));
			return false;
		}

		FFinishListing Finish;
		TStrongObjectPtr<UMetaSoundNodeClassListAsyncResult> Result;
		double StartTime;
	};
}

UMetaSoundNodeClassListAsyncResult* Metasound::Editor::NodeClass::StartListing(FFinishListing&& Finish)
{
	return Private::FNodeClassListing::Start(MoveTemp(Finish));
}

bool Metasound::Editor::NodeClass::IsAddable(const Metasound::Frontend::FMetaSoundClassInfo& Info)
{
	return Private::IsAddableClassType(Info.ClassType)
		&& EnumHasAnyFlags(Info.AccessFlags, EMetasoundFrontendClassAccessFlags::Referenceable);
}

FString Metasound::Editor::NodeClass::SegmentName(const FName Segment)
{
	return Segment.IsNone() ? FString() : Segment.ToString();
}
