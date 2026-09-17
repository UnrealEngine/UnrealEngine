// Copyright Epic Games, Inc. All Rights Reserved.

#include "GraphDsl/DslMetaKeywords.h"

#include "GraphDsl/DslAtomClassify.h"
#include "GraphDsl/DslFormArgs.h"
#include "GraphDsl/DslRefs.h"

namespace UE::GraphDsl::Meta
{
	TConstArrayView<FDslMetaKeywordDesc> GetMetaKeywordTable()
	{
		static const FDslMetaKeywordDesc Table[] =
		{
			{ EDslMetaKeyword::Pos,    TEXT("pos"),    PosToken,    /*bAdvisory*/ true,  /*bServiceOwned*/ false, TEXT("[x y] with two numbers") },
			{ EDslMetaKeyword::Pinned, TEXT("pinned"), PinnedToken, /*bAdvisory*/ true,  /*bServiceOwned*/ false, TEXT("true or false (the note bubble's pinned state)") },
			{ EDslMetaKeyword::Event,  TEXT("event"),  EventToken,  /*bAdvisory*/ false, /*bServiceOwned*/ false, TEXT("the name of the custom event a Create Event node binds") },
			{ EDslMetaKeyword::Class,  TEXT("class"),  ClassToken,  /*bAdvisory*/ false, /*bServiceOwned*/ false, TEXT("the /Script/Module.Class path of the class declaring the one overload an ambiguous node type name should create") },
			{ EDslMetaKeyword::Id,     TEXT("id"),     IdToken,     /*bAdvisory*/ true,  /*bServiceOwned*/ true,  TEXT("read-side node identity; stripped by the service before Lower") },
			{ EDslMetaKeyword::Delete, TEXT("delete"), DeleteToken, /*bAdvisory*/ false, /*bServiceOwned*/ true,  TEXT("marks a top-level (head Name :!delete) entry tombstone; consumed by the service") },
			{ EDslMetaKeyword::Label,  TEXT("label"),  LabelToken,  /*bAdvisory*/ false, /*bServiceOwned*/ false, TEXT("the entry-local statement label that (goto ...) forms target") },
			{ EDslMetaKeyword::Version, TEXT("version"), VersionToken, /*bAdvisory*/ false, /*bServiceOwned*/ false, TEXT("the pinned asset version, like \"1.3\", when it differs from the exposed version") },
			{ EDslMetaKeyword::Enabled, TEXT("enabled"), EnabledToken, /*bAdvisory*/ false, /*bServiceOwned*/ false, TEXT("true or false; false disables the form's node") },
		};
		return Table;
	}

	const FDslMetaKeywordDesc* FindMetaKeyword(const FString& MetaName)
	{
		for (const FDslMetaKeywordDesc& Desc : GetMetaKeywordTable())
		{
			// Metadata matching must agree with FindKeywordValue and the diff planner.
			if (MetaName.Equals(Desc.Name, ESearchCase::IgnoreCase))
			{
				return &Desc;
			}
		}
		return nullptr;
	}

	EDslMetaExtract ExtractPair(
		const FString& MetaName, const FDslForm& Value, const TArray<FString>& Supported,
		FDslMetaValues& OutValues, FString& OutIssue)
	{
		const FDslMetaKeywordDesc* Desc = FindMetaKeyword(MetaName);
		if (Desc == nullptr)
		{
			OutIssue = FString::Printf(TEXT("unknown metadata keyword ':!%s'; ignored"), *MetaName);
			return EDslMetaExtract::Ignored;
		}
		if (Desc->bServiceOwned)
		{
			// Direct domain calls must not treat service-owned metadata as authored state.
			OutIssue = FString::Printf(TEXT("%s is consumed by the service before a dialect sees the document; ignored"), Desc->Token);
			return EDslMetaExtract::Ignored;
		}
		bool bSupported = false;
		for (const FString& Name : Supported)
		{
			bSupported |= Name.Equals(Desc->Name, ESearchCase::IgnoreCase);
		}
		if (!bSupported)
		{
			OutIssue = FString::Printf(TEXT("%s is not supported here; ignored"), Desc->Token);
			return EDslMetaExtract::Ignored;
		}

		switch (Desc->Keyword)
		{
		case EDslMetaKeyword::Pos:
		{
			FIntPoint Parsed = FIntPoint::ZeroValue;
			if (Refs::TryParsePosValue(Value, Parsed))
			{
				OutValues.Pos = Parsed;
				return EDslMetaExtract::Applied;
			}
			OutIssue = TEXT(":!pos expects [x y] with two numbers; ignored - auto-layout places the node");
			return EDslMetaExtract::Ignored;
		}
		case EDslMetaKeyword::Pinned:
		{
			if (Value.Kind == EDslFormKind::Bool)
			{
				OutValues.Pinned = Value.bBoolValue;
				return EDslMetaExtract::Applied;
			}
			OutIssue = FString::Printf(TEXT(":!pinned expects true or false, got %s; ignored"), *DescribeForm(Value));
			return EDslMetaExtract::Ignored;
		}
		case EDslMetaKeyword::Event:
		{
			FString EventName;
			if (Forms::TryNameText(Value, EventName))
			{
				OutValues.EventName = MoveTemp(EventName);
				return EDslMetaExtract::Applied;
			}
			OutIssue = FString::Printf(TEXT(":!event expects an event name, got: %s"), *DescribeForm(Value));
			return EDslMetaExtract::Error;
		}
		case EDslMetaKeyword::Class:
		{
			FString ClassPath;
			if (Forms::TryNameText(Value, ClassPath))
			{
				OutValues.DeclaringClassPath = MoveTemp(ClassPath);
				return EDslMetaExtract::Applied;
			}
			OutIssue = FString::Printf(TEXT(":!class expects a class path, got: %s"), *DescribeForm(Value));
			return EDslMetaExtract::Error;
		}
		case EDslMetaKeyword::Label:
		{
			FString Label;
			// Malformed labels fail hard: a later (goto ...) would otherwise miss its target.
			if (Forms::TryNameText(Value, Label))
			{
				OutValues.Label = MoveTemp(Label);
				return EDslMetaExtract::Applied;
			}
			OutIssue = FString::Printf(TEXT(":!label expects a label name, got: %s"), *DescribeForm(Value));
			return EDslMetaExtract::Error;
		}
		case EDslMetaKeyword::Version:
		{
			FString Version;
			// Malformed versions fail hard: dropping one would silently unpin the asset version.
			if (Forms::TryNameText(Value, Version))
			{
				OutValues.Version = MoveTemp(Version);
				return EDslMetaExtract::Applied;
			}
			OutIssue = FString::Printf(TEXT(":!version expects a version like \"1.3\", got: %s"), *DescribeForm(Value));
			return EDslMetaExtract::Error;
		}
		case EDslMetaKeyword::Enabled:
		{
			// Malformed values fail hard: dropping one would silently re-enable a disabled node.
			if (Value.Kind == EDslFormKind::Bool)
			{
				OutValues.Enabled = Value.bBoolValue;
				return EDslMetaExtract::Applied;
			}
			OutIssue = FString::Printf(TEXT(":!enabled expects true or false, got: %s"), *DescribeForm(Value));
			return EDslMetaExtract::Error;
		}
		default:
			break;
		}
		OutIssue = FString::Printf(TEXT("unknown metadata keyword ':!%s'; ignored"), *MetaName);
		return EDslMetaExtract::Ignored;
	}

	void AppendPos(TArray<FDslForm>& Items, const FIntPoint& Pos)
	{
		Items.Add(FDslForm::MakeSymbol(PosToken));
		Items.Add(FDslForm::MakeArray({ FDslForm::MakeInt(Pos.X), FDslForm::MakeInt(Pos.Y) }));
	}

	void AppendPinned(TArray<FDslForm>& Items)
	{
		Items.Add(FDslForm::MakeSymbol(PinnedToken));
		Items.Add(FDslForm::MakeBool(true));
	}

	void AppendEvent(TArray<FDslForm>& Items, const FString& EventName)
	{
		Items.Add(FDslForm::MakeSymbol(EventToken));
		// The event belongs to the graph, so it is written in backticks like other graph names.
		Items.Add(FDslForm::MakeExternalName(EventName));
	}

	void AppendClass(TArray<FDslForm>& Items, const FString& ClassPath)
	{
		Items.Add(FDslForm::MakeSymbol(ClassToken));
		// A path describes a type rather than naming graph state: bare where it can be.
		Items.Add(Atoms::IsSafeBareAtom(ClassPath)
			? FDslForm::MakeSymbol(ClassPath)
			: FDslForm::MakeString(ClassPath));
	}

	void AppendLabel(TArray<FDslForm>& Items, const FString& Label)
	{
		Items.Add(FDslForm::MakeSymbol(LabelToken));
		// The label is local to the document, like a bind name.
		Items.Add(Atoms::IsSafeBareAtom(Label)
			? FDslForm::MakeSymbol(Label)
			: FDslForm::MakeExternalName(Label));
	}

	void AppendVersion(TArray<FDslForm>& Items, const FString& Version)
	{
		Items.Add(FDslForm::MakeSymbol(VersionToken));
		// A string: versions like 1.3 would otherwise print as float literals.
		Items.Add(FDslForm::MakeString(Version));
	}

	void AppendEnabledFalse(TArray<FDslForm>& Items)
	{
		Items.Add(FDslForm::MakeSymbol(EnabledToken));
		Items.Add(FDslForm::MakeBool(false));
	}
}
