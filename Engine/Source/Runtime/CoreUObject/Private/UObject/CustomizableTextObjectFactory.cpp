// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UObject/CustomizableTextObjectFactory.h"

#include "CoreMinimal.h"
#include "Misc/Parse.h"
#include "Misc/FeedbackContext.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/ObjectInstancingGraph.h"
#include "UObject/OverriddenPropertySet.h"
#include "UObject/OverridableManager.h"

#if WITH_EDITOR

namespace
{
	ICustomizableTextObjectImporter* GCustomizableTextObjectImporter = nullptr;

	// Gets a "BEGIN" string. Returns true if gotten; if not gotten, doesn't affect anything.
	bool GetBEGIN(const TCHAR** Stream, const TCHAR* Match)
	{
		const TCHAR* Original = *Stream;
		if (FParse::Command(Stream, TEXT("BEGIN")) && FParse::Command(Stream, Match))
		{
			return true;
		}
		*Stream = Original;
		return false;
	}

	// Gets an "END" string. Returns true if gotten; if not gotten, doesn't affect anything.
	bool GetEND(const TCHAR** Stream, const TCHAR* Match)
	{
		const TCHAR* Original = *Stream;
		if (FParse::Command(Stream, TEXT("END")) && FParse::Command(Stream, Match))
		{
			return true;
		}
		*Stream = Original;
		return false;
	}
}

void SetCustomizableTextObjectImporter(ICustomizableTextObjectImporter* InImporter)
{
	GCustomizableTextObjectImporter = InImporter;
}

ICustomizableTextObjectImporter* GetCustomizableTextObjectImporter()
{
	return GCustomizableTextObjectImporter;
}

// Util to ensure that InName is a valid name for a new object within InParent. Will rename any existing object within InParent if it is called InName.
void FCustomizableTextObjectFactory::ClearObjectNameUsage(UObject* InParent, FName InName)
{
	// Make sure this name is unique within the scope of InParent.
	UObject* Found = nullptr;
	if ((InName != NAME_None) && (InParent != nullptr))
	{
		Found = FindObject<UObject>(InParent, *InName.ToString());
	}

	// If there is already another object in the same scope with this name, rename it.
	while (Found)
	{
		check(Found->GetOuter() == InParent);

		Found->Rename(nullptr, nullptr, REN_DontCreateRedirectors);

		// It's possible after undo for there to be multiple objects with the same name in the way, rename all of them
		Found = FindObject<UObject>(InParent, *InName.ToString());
	}
}

// Constructor for the factory; takes a context for emitting warnings such as GWarn
FCustomizableTextObjectFactory::FCustomizableTextObjectFactory(FFeedbackContext* InWarningContext)
	: WarningContext(InWarningContext)
{
}

// Parses a text buffer and factories objects from it, subject to the restrictions imposed by CanCreateClass()
void FCustomizableTextObjectFactory::ProcessBuffer(UObject* InParent, EObjectFlags Flags, const FString& TextBuffer)
{
	ProcessBuffer(InParent, Flags, *TextBuffer);
}

void FCustomizableTextObjectFactory::ProcessBuffer(UObject* InParent, EObjectFlags Flags, const TCHAR* Buffer)
{
	// We keep a mapping of new, empty sequence objects to their property text.
	// We want to create all new SequenceObjects first before importing their properties (which will create links)
	TArray<UObject*>			NewObjects;
	TMap<UObject*,FString>		PropMap;

	FParse::Next( &Buffer );

	int32 NestedDepth     = 0;
	int32 OmittedOuterObj = 0; // zero signifies "nothing omitted"

	const bool bT3DOverrideEnabled = FOverridableSerializationLogic::HasCapabilities(FOverridableSerializationLogic::ECapabilities::T3DSerialization);

	// Local graphs to use for objects that require dedicated instancing graphs.
	TMap<UObject*, FObjectInstancingGraph> DedicatedGraphs;

	FString StrLine;
	while( FParse::Line(&Buffer,StrLine) )
	{
		const TCHAR* Str = *StrLine;
		if( GetBEGIN(&Str, TEXT("OBJECT")) || (NestedDepth == 0 && GetBEGIN(&Str, TEXT("ACTOR"))) )
		{
			++NestedDepth;
			if (OmittedOuterObj > 0)
			{
				if (NestedDepth > OmittedOuterObj)
				{
					continue;
				}
				ensure(OmittedOuterObj == NestedDepth);
				// clear the omitted outer, we've parsed passed it
				OmittedOuterObj = 0;
			}

			UClass* ObjClass;
			if( ParseObject<UClass>( Str, TEXT("CLASS="), ObjClass, nullptr ) )
			{
				bool bOmitSubObjects = false;
				if (!CanCreateClass(ObjClass, bOmitSubObjects))
				{
					if (bOmitSubObjects)
					{
						OmittedOuterObj = NestedDepth;
					}
					continue;
				}

				FName ObjName(NAME_None);
				FParse::Value( Str, TEXT("NAME="), ObjName );

				// Setup archetype
				UObject* ObjArchetype = nullptr;
				FString ObjArchetypeName;
				if (FParse::Value(Str, TEXT("ARCHETYPE="), ObjArchetypeName))
				{
					ObjArchetype = LoadObject<UObject>(nullptr, *ObjArchetypeName, nullptr, LOAD_None, nullptr);
				}

				FName OverriddenOperationName = NAME_None;
				TOptional<EOverriddenPropertyOperation> OverriddenOperation;
				const bool bParsed = FParse::Value(Str,TEXT("OverriddenOperation="),OverriddenOperationName);
				if (bParsed && bT3DOverrideEnabled)
				{
					OverriddenOperation = GetOverriddenOperationFromName(OverriddenOperationName);
				}

				UObject* ObjectParent = InParent ? InParent : GetParentForNewObject(ObjClass);

				// Make sure we are allowed to create this object
				if(!CanCreateObject(ObjectParent, ObjClass, ObjName))
				{
					continue;
				}

				// Make sure this name is not used by anything else. Will rename other stuff if necessary
				UpdateObjectName(ObjClass, ObjectParent, ObjName);
				ClearObjectNameUsage(ObjectParent, ObjName);

				// Spawn the object and reset it's archetype
				FObjectInstancingGraph TempGraph;
				bool bUseDedicatedInstancingGraph = FOverridableSerializationLogic::ShouldUseDedicatedInstancingGraphForNewObject(ObjClass, Flags, ObjArchetype, bT3DOverrideEnabled && OverriddenOperation);
				UObject* CreatedObject = NewObject<UObject>(ObjectParent, ObjClass, ObjName, Flags, ObjArchetype, !!ObjectParent, bUseDedicatedInstancingGraph ? &TempGraph : &InstanceGraph);
				if (bUseDedicatedInstancingGraph)
				{
					if (!TempGraph.HasDestinationRoot())
					{
						TempGraph.SetDestinationRoot(CreatedObject);
					}
					DedicatedGraphs.Emplace(CreatedObject, MoveTemp(TempGraph));
				}

				// Overridable handling
				if (bT3DOverrideEnabled)
				{
					if (OverriddenOperation.IsSet())
					{
						FOverridableManager::Get().RestoreOverrideOperation(CreatedObject, OverriddenOperation.GetValue(), /*bNeedsSubObjectTemplateInstantiation*/true);
					}
					else
					{
						FOverridableManager::Get().Disable(CreatedObject);
					}
				}

				// Get property text for the new object.
				FString PropText, PropLine;
				FString SubObjText;
				int32 ObjDepth = 1;
				while ( FParse::Line( &Buffer, PropLine ) )
				{
					const TCHAR* PropStr = *PropLine;

					// Track how deep we are in contained sets of sub-objects.
					bool bEndLine = false;
					if( GetBEGIN(&PropStr, TEXT("OBJECT")) )
					{
						ObjDepth++;
					}
					else if( GetEND(&PropStr, TEXT("OBJECT")) || (ObjDepth == 1 && GetEND(&PropStr, TEXT("ACTOR"))) )
					{
						bEndLine = true;

						// When close out our initial BEGIN OBJECT, we are done with this object.
						if(ObjDepth == 1)
						{
							break;
						}
					}

					PropText += *PropLine;
					PropText += TEXT("\r\n");

					if(bEndLine)
					{
						ObjDepth--;
					}
				}

				// Save property text and possibly sub-object text.
				PropMap.Add(CreatedObject, *PropText);
				NewObjects.Add(CreatedObject);
			}
		}
		else if (GetEND(&Str, TEXT("OBJECT")) || (NestedDepth == 1 && GetEND(&Str, TEXT("ACTOR"))))
		{
			--NestedDepth;
		}
		else
		{
			ProcessUnidentifiedLine(StrLine);
		}
	}

	// Apply the property text to each of the created objects
	ICustomizableTextObjectImporter* Importer = GetCustomizableTextObjectImporter();
	for (int32 i = 0; i < NewObjects.Num(); ++i)
	{
		UObject* CreatedObject = NewObjects[i];
		const FString& PropText = PropMap.FindChecked(CreatedObject);

		FObjectInstancingGraph* InstanceGraphToUse = DedicatedGraphs.Find(CreatedObject);
		if (!InstanceGraphToUse)
		{
			InstanceGraphToUse = &InstanceGraph;
		}

		// Import the properties (via the editor-registered importer) and give the derived factory a shot at it
		if (Importer && Importer->ImportObjectProperties(CreatedObject, *PropText, WarningContext, InstanceGraphToUse))
		{
			ProcessConstructedObject(CreatedObject);
		}
	}
	PostProcessConstructedObjects();
}


bool FCustomizableTextObjectFactory::CanCreateObjectsFromText( const FString& TextBuffer ) const
{
	bool bCanCreate = false;

	const TCHAR* Buffer = *TextBuffer;
	const TCHAR* BufferEnd = Buffer + FCString::Strlen(Buffer);

	FParse::Next( &Buffer );

	int32 NestedDepth     = 0;
	int32 OmittedOuterObj = 0; // zero signifies "nothing omitted"

	FString StrLine;
	while( FParse::Line(&Buffer,StrLine) )
	{
		const TCHAR* Str = *StrLine;
		if( GetBEGIN(&Str,TEXT("OBJECT")) || (NestedDepth == 0 && GetBEGIN(&Str, TEXT("ACTOR"))) )
		{
			++NestedDepth;
			if (OmittedOuterObj > 0)
			{
				if (NestedDepth > OmittedOuterObj)
				{
					continue;
				}
				ensure(OmittedOuterObj == NestedDepth);
				// clear the omitted outer, we've parsed passed it
				OmittedOuterObj = 0;
			}

			UClass* ObjClass;
			if (ParseObject<UClass>(Str, TEXT("CLASS="), ObjClass, nullptr))
			{
				bool bOmitSubObjects = false;;
				if (CanCreateClass(ObjClass, bOmitSubObjects))
				{
					bCanCreate = true;
					break;
				}
				else if (bOmitSubObjects)
				{
					OmittedOuterObj = NestedDepth;
				}
			}
		}
		else if ( GetEND(&Str, TEXT("OBJECT")) || (NestedDepth == 1 && GetEND(&Str, TEXT("ACTOR"))) )
		{
			--NestedDepth;
		}
	}
	return bCanCreate;
}

/** Return true if the an object of type ObjectClass is allowed to be created; If false is returned, the object and subobjects will be ignored. */
bool FCustomizableTextObjectFactory::CanCreateClass(UClass* ObjectClass, bool& bOmitSubObjs) const
{
	return false;
}

bool FCustomizableTextObjectFactory::CanCreateObject(UObject* InParent, UClass* ObjectClass,
	const FName& InDesiredName) const
{
	return true;
}

/** This is called on each created object after PreEditChange and the property text is imported, but before PostEditChange */
void FCustomizableTextObjectFactory::ProcessConstructedObject(UObject* CreatedObject)
{
}

#endif // WITH_EDITOR
