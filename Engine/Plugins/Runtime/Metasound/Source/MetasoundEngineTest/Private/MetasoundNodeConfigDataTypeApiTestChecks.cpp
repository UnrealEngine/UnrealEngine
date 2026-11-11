// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetasoundNodeConfigDataTypeApiTestChecks.h"

#if WITH_DEV_AUTOMATION_TESTS

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS

namespace Metasound::Test::NodeConfigDataTypeApiChecks
{
	namespace ChecksPrivate
	{
		// A vertex is named by its direction and name, so a description identifies it, and sorted descriptions compare vertex sets.
		static FString DescribeVertex(FName InVertexName, EVertexDirection InDirection)
		{
			const TCHAR* Direction = (InDirection == EVertexDirection::Input) ? TEXT("input") : TEXT("output");
			return FString::Printf(TEXT("%s %s"), Direction, *InVertexName.ToString());
		}

		static FString DescribeVertices(TArray<FString> InVertices)
		{
			InVertices.Sort();
			return FString::Printf(TEXT("[%s]"), *FString::Join(InVertices, TEXT(", ")));
		}

		static bool HaveSameVertices(TArray<FString> InLHS, TArray<FString> InRHS)
		{
			InLHS.Sort();
			InRHS.Sort();
			return InLHS == InRHS;
		}

		static TArray<FString> GetChangedVertices(const TArray<FMetaSoundFrontendVertexDataTypeChange>& InChanges,
			EMetaSoundFrontendVertexChangeKind InKind)
		{
			TArray<FString> Vertices;
			for (const FMetaSoundFrontendVertexDataTypeChange& Change : InChanges)
			{
				if (Change.Kind == InKind)
				{
					Vertices.Add(DescribeVertex(Change.VertexName, Change.Direction));
				}
			}
			return Vertices;
		}

		template<typename VertexType>
		static const VertexType* FindVertexByName(const TArray<VertexType>& InVertices, FName InName)
		{
			return InVertices.FindByPredicate([InName](const VertexType& InVertex)
			{
				return InVertex.Name == InName;
			});
		}

		static const FMetasoundFrontendClassVertex* FindClassVertex(const FMetasoundFrontendClassInterface& InInterface, FName InVertexName,
			EVertexDirection InDirection)
		{
			if (InDirection == EVertexDirection::Input)
			{
				return FindVertexByName(InInterface.Inputs, InVertexName);
			}
			return FindVertexByName(InInterface.Outputs, InVertexName);
		}

		static FString LexAccessType(EMetasoundFrontendVertexAccessType InAccessType)
		{
			switch (InAccessType)
			{
				case EMetasoundFrontendVertexAccessType::Value:
					return TEXT("Value");

				case EMetasoundFrontendVertexAccessType::Reference:
					return TEXT("Reference");

				case EMetasoundFrontendVertexAccessType::Unset:
				default:
					return TEXT("Unset");
			}
		}

		// Update asserts on vertex counts, so an interface with a repeated name in one direction would abort the dry run.
		template<typename ClassVertexType>
		static void AddDuplicateNames(const TArray<ClassVertexType>& InVertices, const TCHAR* InDirection, TArray<FString>& OutMismatches)
		{
			TSet<FName> Names;
			for (const ClassVertexType& Vertex : InVertices)
			{
				bool bIsAlreadyInSet = false;
				Names.Add(Vertex.Name, &bIsAlreadyInSet);
				if (bIsAlreadyInSet)
				{
					OutMismatches.Add(FString::Printf(TEXT("The returned interface repeats the %s name %s"), InDirection, *Vertex.Name.ToString()));
				}
			}
		}

		// The vertices the builder retypes, adds, and removes when it applies a class interface to a node interface.
		struct FVertexDiff
		{
			TArray<FString> Retyped;
			TArray<FString> Added;
			TArray<FString> Removed;
		};

		static FVertexDiff DiffByDryRunUpdate(const FMetasoundFrontendClassInterface& InBefore, const FMetasoundFrontendClassInterface& InAfter)
		{
			// A node presenting InBefore has this node interface, as node construction builds it.
			const FMetasoundFrontendNodeInterface NodeBefore(InBefore);
			FVertexDiff Diff;
			auto OnInputRemoved = [&Diff](const FMetasoundFrontendVertex& InVertex)
			{
				Diff.Removed.Add(DescribeVertex(InVertex.Name, EVertexDirection::Input));
			};
			auto OnOutputRemoved = [&Diff](const FMetasoundFrontendVertex& InVertex)
			{
				Diff.Removed.Add(DescribeVertex(InVertex.Name, EVertexDirection::Output));
			};
			auto OnInputTypeChanged = [&Diff](const FMetasoundFrontendVertex& InVertex)
			{
				Diff.Retyped.Add(DescribeVertex(InVertex.Name, EVertexDirection::Input));
			};
			auto OnOutputTypeChanged = [&Diff](const FMetasoundFrontendVertex& InVertex)
			{
				Diff.Retyped.Add(DescribeVertex(InVertex.Name, EVertexDirection::Output));
			};

			FMetasoundFrontendNodeInterface DryRun = NodeBefore;
			PRAGMA_DISABLE_INTERNAL_WARNINGS
			DryRun.Update(InAfter, OnInputRemoved, OnOutputRemoved, OnInputTypeChanged, OnOutputTypeChanged);
			PRAGMA_ENABLE_INTERNAL_WARNINGS

			// Update has no callback for an added vertex.
			auto AddNewVertices = [&Diff](const TArray<FMetasoundFrontendVertex>& InBeforeVertices,
				const TArray<FMetasoundFrontendVertex>& InAfterVertices, EVertexDirection InDirection)
			{
				for (const FMetasoundFrontendVertex& AfterVertex : InAfterVertices)
				{
					if (!FindVertexByName(InBeforeVertices, AfterVertex.Name))
					{
						Diff.Added.Add(DescribeVertex(AfterVertex.Name, InDirection));
					}
				}
			};
			AddNewVertices(NodeBefore.Inputs, DryRun.Inputs, EVertexDirection::Input);
			AddNewVertices(NodeBefore.Outputs, DryRun.Outputs, EVertexDirection::Output);
			return Diff;
		}

		template<typename ClassVertexType>
		static void AddEquivalenceMismatches(const TArray<ClassVertexType>& InReturned, const TArray<ClassVertexType>& InDerived,
			const TCHAR* InDirection, TArray<FString>& OutMismatches)
		{
			if (InReturned.Num() != InDerived.Num())
			{
				OutMismatches.Add(FString::Printf(TEXT("The returned interface has %d %s vertices and the derived interface has %d"),
					InReturned.Num(), InDirection, InDerived.Num()));
			}

			for (const ClassVertexType& Returned : InReturned)
			{
				const ClassVertexType* Derived = FindVertexByName(InDerived, Returned.Name);
				if (!Derived)
				{
					OutMismatches.Add(FString::Printf(TEXT("The derived interface has no %s %s"), InDirection, *Returned.Name.ToString()));
				}
				else if (!ClassVertexType::IsFunctionalEquivalent(Returned, *Derived))
				{
					OutMismatches.Add(FString::Printf(
						TEXT("The %s %s differs: returned data type %s and access %s, derived data type %s and access %s"),
						InDirection, *Returned.Name.ToString(), *Returned.TypeName.ToString(), *LexAccessType(Returned.AccessType),
						*Derived->TypeName.ToString(), *LexAccessType(Derived->AccessType)));
				}
			}
		}
	} // namespace ChecksPrivate

	FMetasoundFrontendClassInterface CreateClassInterface(const FMetaSoundFrontendNodeConfiguration& InConfiguration,
		const FMetasoundFrontendClass& InClass)
	{
		const TInstancedStruct<FMetasoundFrontendClassInterface> Override = InConfiguration.OverrideDefaultInterface(InClass);
		return Override.IsValid() ? Override.Get() : InClass.GetDefaultInterface();
	}

	FMetasoundFrontendNode MakeNodePresenting(const FMetasoundFrontendClass& InClass, const FMetasoundFrontendClassInterface& InInterface)
	{
		FMetasoundFrontendNode Node(InClass, TInstancedStruct<FMetaSoundFrontendNodeConfiguration>());
		Node.ClassInterfaceOverride = TInstancedStruct<FMetasoundFrontendClassInterface>::Make(InInterface);
		Node.Interface = FMetasoundFrontendNodeInterface(InInterface);
		return Node;
	}

	FSetResult SetVertexDataType(FMetaSoundFrontendNodeConfiguration& InOutConfiguration, const FMetasoundFrontendClass& InClass,
		const FMetasoundFrontendClassInterface& InBefore, FName InVertexName, EVertexDirection InDirection, FName InDataType)
	{
		const FMetasoundFrontendNode Node = MakeNodePresenting(InClass, InBefore);
		FSetResult Result;
		Result.bCanSet = InOutConfiguration.CanSetVertexDataType(InClass, Node, InVertexName, InDirection, InDataType, &Result.Changes);
		Result.ClassInterface = InOutConfiguration.TrySetVertexDataType(InClass, Node, InVertexName, InDirection, InDataType)
			? InOutConfiguration.OverrideDefaultInterface(InClass) : TInstancedStruct<FMetasoundFrontendClassInterface>();
		return Result;
	}

	TArray<FString> FindSetAgreementMismatches(const FSetResult& InSet)
	{
		TArray<FString> Mismatches;
		const bool bSet = InSet.ClassInterface.IsValid();
		if (InSet.bCanSet != bSet)
		{
			Mismatches.Add(FString::Printf(TEXT("CanSetVertexDataType answered %s and TrySetVertexDataType %s"),
				InSet.bCanSet ? TEXT("true") : TEXT("false"), bSet ? TEXT("returned an interface") : TEXT("refused")));
		}
		return Mismatches;
	}

	TArray<FString> FindChangeListMismatches(const FMetasoundFrontendClassInterface& InBefore, FName InVertexName, EVertexDirection InDirection,
		const FSetResult& InSet)
	{
		using namespace ChecksPrivate;

		TArray<FString> Mismatches = FindSetAgreementMismatches(InSet);
		if (!InSet.ClassInterface.IsValid())
		{
			Mismatches.Add(TEXT("The set was refused, so there is no returned interface to compare"));
			return Mismatches;
		}
		const FMetasoundFrontendClassInterface& After = InSet.ClassInterface.Get();

		const FMetaSoundFrontendVertexDataTypeChange* RequestedChange = InSet.Changes.FindByPredicate(
			[InVertexName, InDirection](const FMetaSoundFrontendVertexDataTypeChange& InChange)
			{
				return (InChange.VertexName == InVertexName) && (InChange.Direction == InDirection);
			});
		const FMetasoundFrontendClassVertex* RequestedBefore = FindClassVertex(InBefore, InVertexName, InDirection);
		if (!RequestedChange)
		{
			Mismatches.Add(FString::Printf(TEXT("The change list does not name the requested %s"), *DescribeVertex(InVertexName, InDirection)));
		}
		else if (RequestedBefore && (RequestedBefore->TypeName == RequestedChange->DataType))
		{
			Mismatches.Add(FString::Printf(TEXT("The set leaves the requested %s at %s, so no update can show it. Request a different data type"),
				*DescribeVertex(InVertexName, InDirection), *RequestedBefore->TypeName.ToString()));
		}

		const int32 NumMismatchesBeforeNames = Mismatches.Num();
		AddDuplicateNames(After.Inputs, TEXT("input"), Mismatches);
		AddDuplicateNames(After.Outputs, TEXT("output"), Mismatches);
		if (Mismatches.Num() != NumMismatchesBeforeNames)
		{
			return Mismatches;
		}

		const FVertexDiff Diff = DiffByDryRunUpdate(InBefore, After);
		struct FKindCheck
		{
			const TCHAR* Description = TEXT("");
			EMetaSoundFrontendVertexChangeKind Kind = EMetaSoundFrontendVertexChangeKind::Retyped;
			const TArray<FString>* Updated = nullptr;
		};
		const FKindCheck KindChecks[] =
		{
			{ TEXT("retypes"), EMetaSoundFrontendVertexChangeKind::Retyped, &Diff.Retyped },
			{ TEXT("adds"), EMetaSoundFrontendVertexChangeKind::Added, &Diff.Added },
			{ TEXT("removes"), EMetaSoundFrontendVertexChangeKind::Removed, &Diff.Removed }
		};
		for (const FKindCheck& KindCheck : KindChecks)
		{
			const TArray<FString> Reported = GetChangedVertices(InSet.Changes, KindCheck.Kind);
			if (!HaveSameVertices(Reported, *KindCheck.Updated))
			{
				Mismatches.Add(FString::Printf(TEXT("The update %s %s, and the change list names %s"), KindCheck.Description,
					*DescribeVertices(*KindCheck.Updated), *DescribeVertices(Reported)));
			}
		}

		// Update compares data type names only, so the data types and access types the entries carry are checked here. A removed entry
		// describes the vertex before the set.
		for (const FMetaSoundFrontendVertexDataTypeChange& Change : InSet.Changes)
		{
			const FString Vertex = DescribeVertex(Change.VertexName, Change.Direction);
			const bool bIsRemoved = (Change.Kind == EMetaSoundFrontendVertexChangeKind::Removed);
			const FMetasoundFrontendClassVertex* DeclaredVertex = FindClassVertex(bIsRemoved ? InBefore : After, Change.VertexName, Change.Direction);
			const TCHAR* Source = bIsRemoved ? TEXT("the interface before the set") : TEXT("the returned interface");
			if (!DeclaredVertex)
			{
				Mismatches.Add(FString::Printf(TEXT("%s is not in %s"), *Vertex, Source));
				continue;
			}

			if (DeclaredVertex->TypeName != Change.DataType)
			{
				Mismatches.Add(FString::Printf(TEXT("%s carries data type %s and %s gives it %s"), *Vertex, *Change.DataType.ToString(), Source,
					*DeclaredVertex->TypeName.ToString()));
			}

			if (FMetasoundFrontendClassVertex::GetEffectiveAccessType(DeclaredVertex->AccessType)
				!= FMetasoundFrontendClassVertex::GetEffectiveAccessType(Change.AccessType))
			{
				Mismatches.Add(FString::Printf(TEXT("%s carries access %s and %s gives it %s"), *Vertex, *LexAccessType(Change.AccessType),
					Source, *LexAccessType(DeclaredVertex->AccessType)));
			}
		}

		return Mismatches;
	}

	TArray<FString> FindDerivedInterfaceMismatches(const FMetaSoundFrontendNodeConfiguration& InMutatedConfiguration,
		const FMetasoundFrontendClass& InClass, const FSetResult& InSet)
	{
		using namespace ChecksPrivate;

		TArray<FString> Mismatches;
		if (InClass.Metadata.GetType() != EMetasoundFrontendClassType::External)
		{
			return Mismatches;
		}

		if (!InSet.ClassInterface.IsValid())
		{
			Mismatches.Add(TEXT("The set was refused or returned no interface, so there is nothing to compare"));
			return Mismatches;
		}

		// A configuration that does not override the interface leaves the node with the class's own.
		const TInstancedStruct<FMetasoundFrontendClassInterface> Override = InMutatedConfiguration.OverrideDefaultInterface(InClass);
		const FMetasoundFrontendClassInterface& Derived = Override.IsValid() ? Override.Get() : InClass.GetDefaultInterface();
		const FMetasoundFrontendClassInterface& Returned = InSet.ClassInterface.Get();

		// The input check compares the input defaults as well.
		AddEquivalenceMismatches(Returned.Inputs, Derived.Inputs, TEXT("input"), Mismatches);
		AddEquivalenceMismatches(Returned.Outputs, Derived.Outputs, TEXT("output"), Mismatches);
		return Mismatches;
	}

	FString DescribeMismatches(const TArray<FString>& InMismatches)
	{
		return FString::Join(InMismatches, TEXT("\n"));
	}
} // namespace Metasound::Test::NodeConfigDataTypeApiChecks

PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

#endif // WITH_DEV_AUTOMATION_TESTS
