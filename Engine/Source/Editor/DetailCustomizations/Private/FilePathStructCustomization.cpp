// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "FilePathStructCustomization.h"

#include "Algo/AllOf.h"
#include "Delegates/Delegate.h"
#include "DetailWidgetRow.h"
#include "EditorDirectories.h"
#include "HAL/Platform.h"
#include "HAL/PlatformCrt.h"
#include "HAL/PlatformMisc.h"
#include "Internationalization/Internationalization.h"
#include "Internationalization/Text.h"
#include "Misc/Attribute.h"
#include "Misc/MessageDialog.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "PropertyHandle.h"
#include "Styling/AppStyle.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/Input/SFilePathPicker.h"


#define LOCTEXT_NAMESPACE "FilePathStructCustomization"


/* IDetailCustomization interface
 *****************************************************************************/

void FFilePathStructCustomization::CustomizeChildren( TSharedRef<IPropertyHandle> StructPropertyHandle, class IDetailChildrenBuilder& StructBuilder, IPropertyTypeCustomizationUtils& StructCustomizationUtils )
{
	/* do nothing */
}


void FFilePathStructCustomization::CustomizeHeader( TSharedRef<IPropertyHandle> StructPropertyHandle, class FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& StructCustomizationUtils )
{
	PathStringProperty = StructPropertyHandle->GetChildHandle("FilePath");

	FString FileTypeFilter;

	// construct file type filter
	const FString& MetaData = StructPropertyHandle->GetMetaData(TEXT("FilePathFilter"));


	bLongPackageName = StructPropertyHandle->HasMetaData(TEXT("LongPackageName"));
	if (!bLongPackageName)
	{
		bRelativeToGameDir = StructPropertyHandle->HasMetaData(TEXT("RelativeToGameDir"));
		GetRelativeToFunctionName = StructPropertyHandle->GetMetaData(TEXT("GetRelativeTo"));
	}

	if (MetaData.IsEmpty())
	{
		FileTypeFilter = TEXT("All files (*.*)|*.*");
	}
	else
	{
		if (MetaData.Contains(TEXT("|"))) // If MetaData follows the Description|ExtensionList format, use it as is
		{
			FileTypeFilter = MetaData;
		}
		else
		{
			FileTypeFilter = FString::Printf(TEXT("%s files (*.%s)|*.%s"), *MetaData, *MetaData, *MetaData);
		}
	}

	// create path picker widget
	HeaderRow
		.NameContent()
		[
			StructPropertyHandle->CreatePropertyNameWidget()
		]
		.ValueContent()
		.MaxDesiredWidth(0.0f)
		.MinDesiredWidth(125.0f)
		[
			SNew(SFilePathPicker)
				.BrowseButtonImage(FAppStyle::GetBrush("PropertyWindow.Button_Ellipsis"))
				.BrowseButtonStyle(FAppStyle::Get(), "HoverHintOnly")
				.BrowseButtonToolTip(LOCTEXT("FileButtonToolTipText", "Choose a file from this computer"))
				.BrowseDirectory(FEditorDirectories::Get().GetLastDirectory(ELastDirectory::GENERIC_OPEN))
				.BrowseTitle(LOCTEXT("PropertyEditorTitle", "File picker..."))
				.FilePath(this, &FFilePathStructCustomization::HandleFilePathPickerFilePath)
				.FileTypeFilter(FileTypeFilter)
				.FormatForPlatform(!bLongPackageName)
				.OnPathPicked(this, &FFilePathStructCustomization::HandleFilePathPickerPathPicked)
		];
}


/* FFilePathStructCustomization callbacks
 *****************************************************************************/

FString FFilePathStructCustomization::HandleFilePathPickerFilePath( ) const
{
	FString FilePath;
	PathStringProperty->GetValue(FilePath);

	return FilePath;
}


void FFilePathStructCustomization::HandleFilePathPickerPathPicked( const FString& PickedPath )
{
	if (PickedPath.IsEmpty())
	{
		PathStringProperty->SetValue(PickedPath);
		return;
	}
	else
	{
		FEditorDirectories::Get().SetLastDirectory(ELastDirectory::GENERIC_OPEN, FPaths::GetPath(PickedPath));
	}

	if (bLongPackageName)
	{
		FString LongPackageName;
		FString StringFailureReason;
		if (FPackageName::TryConvertFilenameToLongPackageName(PickedPath, LongPackageName, &StringFailureReason) == false)
		{
			FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(StringFailureReason));
		}

		PathStringProperty->SetValue(LongPackageName);
		return;
	}

	FString SingleValue;
	TArray<FString> MultipleValues;
	if (GetRelativeToDirectories(SingleValue, MultipleValues))
	{
		//A filepath under the relative-to directory will be made relative to the directory
		//Otherwise, the absolute path will be returned unless it doesn't exist, the current path will
		//be kept. This can happen if it's already relative to the directory (tabbing when selected)

		auto GetFinalPath = [&PickedPath](const FString& RelativeTo)
		{
			if (RelativeTo.IsEmpty())
			{
				return PickedPath;
			}

			FString AbsolutePickedPath = FPaths::ConvertRelativePathToFull(PickedPath);

			//Verify if absolute path to file exists. If it was already relative to the directory
			//the absolute will be to binaries and will possibly be garbage
			if (FPaths::FileExists(AbsolutePickedPath))
			{
				//If file is under the relative-to directory, chop off the directory part
				//Otherwise, use the absolute path
				if (FPaths::IsUnderDirectory(AbsolutePickedPath, RelativeTo))
				{
					FPaths::MakePathRelativeTo(AbsolutePickedPath, *RelativeTo);
				}
				return AbsolutePickedPath;
			}
			else
			{
				//If absolute file doesn't exist, it might already be relative to the directory
				//If not, then it might be a manual entry, so keep it untouched either way
				return PickedPath;
			}
		};

		if (!MultipleValues.IsEmpty())
		{
			for (FString& Value : MultipleValues)
			{
				Value = GetFinalPath(Value);
			}
			PathStringProperty->SetPerObjectValues(MultipleValues);
		}
		else
		{
			PathStringProperty->SetValue(GetFinalPath(SingleValue));
		}
	}
	else
	{
		PathStringProperty->SetValue(PickedPath);
	}
}


bool FFilePathStructCustomization::GetRelativeToDirectories(FString& OutSingleValue, TArray<FString>& OutMultipleValues) const
{
	OutSingleValue.Reset();
	OutMultipleValues.Reset();

	DECLARE_DELEGATE_RetVal(FString, FGetRelativeTo);

	auto EnsureTrailingDirectorySeparator = [](FString RelativeTo)
	{
		if (!RelativeTo.IsEmpty() && RelativeTo[RelativeTo.Len() - 1] != TEXT('/') && RelativeTo[RelativeTo.Len() - 1] != TEXT('\\'))
		{
			RelativeTo += TEXT("/");
		}

		return RelativeTo;
	};

	// A fully qualified path, e.g. /Script/ModuleName.ClassName:FunctionName, is a static library function, otherwise it's a function on each object
	if (GetRelativeToFunctionName.Contains(TEXT(".")))
	{
		const UFunction* GetRelativeToFunction = FindObject<UFunction>(nullptr, *GetRelativeToFunctionName, EFindObjectFlags::ExactClass);
		if (ensureMsgf(GetRelativeToFunction && GetRelativeToFunction->HasAnyFunctionFlags(EFunctionFlags::FUNC_Static), TEXT("Invalid GetRelativeTo: %s"), *GetRelativeToFunctionName))
		{
			UObject* GetRelativeToFunctionCDO = GetRelativeToFunction->GetOwnerClass()->GetDefaultObject();
			const FString RelativeTo = FGetRelativeTo::CreateUFunction(GetRelativeToFunctionCDO, GetRelativeToFunction->GetFName()).Execute();
			if (!RelativeTo.IsEmpty())
			{
				OutSingleValue = EnsureTrailingDirectorySeparator(FPaths::ConvertRelativePathToFull(RelativeTo));
				return true;
			}
		}
	}
	else if (!GetRelativeToFunctionName.IsEmpty())
	{
		TArray<UObject*> OuterObjects;
		PathStringProperty->GetOuterObjects(OuterObjects);

		if (!OuterObjects.IsEmpty())
		{
			bool bRelativeToAny = false;
			OutMultipleValues.Reserve(OuterObjects.Num());

			for (UObject* Object : OuterObjects)
			{
				if (const UFunction* GetRelativeToFunction = Object ? Object->FindFunction(*GetRelativeToFunctionName) : nullptr)
				{
					const FString RelativeTo = FGetRelativeTo::CreateUFunction(Object, GetRelativeToFunction->GetFName()).Execute();
					if (!RelativeTo.IsEmpty())
					{
						bRelativeToAny = true;
						OutMultipleValues.Add(EnsureTrailingDirectorySeparator(FPaths::ConvertRelativePathToFull(RelativeTo)));
						continue;
					}
				}

				if (bRelativeToGameDir)
				{
					bRelativeToAny = true;
					OutMultipleValues.Add(EnsureTrailingDirectorySeparator(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir())));
					continue;
				}

				OutMultipleValues.Emplace();
			}

			if (!bRelativeToAny)
			{
				OutMultipleValues.Reset();
			}
			else if (OutMultipleValues.Num() == 1 ||
				Algo::AllOf(TArrayView<FString>(OutMultipleValues.GetData() + 1, OutMultipleValues.Num() - 1), [&OutMultipleValues](const FString& Value) { return FPaths::IsSamePath(Value, OutMultipleValues[0]); }))
			{
				OutSingleValue = MoveTemp(OutMultipleValues[0]);
				OutMultipleValues.Reset();
			}

			return bRelativeToAny;
		}
	}

	if (bRelativeToGameDir)
	{
		OutSingleValue = EnsureTrailingDirectorySeparator(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()));
		return true;
	}

	return false;
}


#undef LOCTEXT_NAMESPACE
