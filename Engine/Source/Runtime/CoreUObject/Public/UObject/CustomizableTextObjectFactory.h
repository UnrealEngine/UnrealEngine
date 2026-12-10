// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Class.h"

class FFeedbackContext;

#if WITH_EDITOR

/**
 * This class is a simple customizable object factory driven from a text buffer.
 * Subclasses need to implement CanCreateClass and ProcessConstructedObject.
 *
 * The editor-only object-properties text import primitive is supplied via
 * ICustomizableTextObjectImporter, which UnrealEd registers at startup so this factory can live in
 * CoreUObject (below UnrealEd). Until an importer is registered (e.g. during early static init,
 * before UnrealEd starts up) ProcessBuffer still creates objects but imports no properties.
 */
class FCustomizableTextObjectFactory
{
protected:
	FFeedbackContext* WarningContext;
	FObjectInstancingGraph InstanceGraph;
public:
	/** Constructor for the factory; takes a context for emitting warnings such as GWarn */
	COREUOBJECT_API FCustomizableTextObjectFactory(FFeedbackContext* InWarningContext);
	virtual ~FCustomizableTextObjectFactory() = default;

	/**
	 *	Parse a text buffer and factories objects from it, subject to the restrictions imposed by CanCreateClass()
	 *
	 *	@param	InParent	Usually the parent sequence, but might be a package for example. Used as outer for created SequenceObjects.
	 *	@param	Flags		Flags used when creating AnimObjects
	 *	@param	TextBuffer	Text buffer with descriptions of nodes
	 */
	COREUOBJECT_API void ProcessBuffer(UObject* InParent, EObjectFlags Flags, const FString& TextBuffer);

	COREUOBJECT_API void ProcessBuffer(UObject* InParent, EObjectFlags Flags, const TCHAR* TextBuffer);

	/**
	 *	Determine if it is possible to create objects from the specified TextBuffer
	 */
	COREUOBJECT_API bool CanCreateObjectsFromText(const FString& TextBuffer) const;

protected:
	/** Return true if the an object of type ObjectClass is allowed to be created; If false is returned, the object and subobjects will be ignored. */
	COREUOBJECT_API virtual bool CanCreateClass(UClass* ObjectClass, bool& bOmitSubObjs) const;

	/** Return true if the an object of type ObjectClass is allowed to be created with a given name under the provided parent; If false is returned, the object and subobjects will be ignored. */
	COREUOBJECT_API virtual bool CanCreateObject(UObject* InParent, UClass* ObjectClass, const FName& InDesiredName) const;

	/** This is called on each created object after the property text is imported */
	COREUOBJECT_API virtual void ProcessConstructedObject(UObject* CreatedObject);

	/** Post handling of constructed objects by the factory */
	virtual void PostProcessConstructedObjects() {};

	/** Provide the opportunity to change the name during import */
	virtual void UpdateObjectName(UClass* ObjectClass, UObject* InParent, FName& InOutObjName) {};

	/** Util to ensure that InName is a valid name for a new object within InParent. Will rename any existing object within InParent if it is called InName. */
	static COREUOBJECT_API void ClearObjectNameUsage(UObject* InParent, FName InName);

	/** If we cant do anything with the line ourselves hand off to child class */
	virtual void ProcessUnidentifiedLine(const FString& StrLine) {}

	/** Allow child class to override new object parent (only called when parent supplied to ProcessBuffer is NULL) */
	virtual UObject* GetParentForNewObject(const UClass* ObjClass) {return nullptr;}
};

/**
 * Backend for FCustomizableTextObjectFactory's object-properties text import. The editor (UnrealEd)
 * registers an implementation wrapping ImportObjectProperties at startup, so the factory can live in
 * CoreUObject and editor modules can use it without depending on UnrealEd. Unbound => property import
 * is skipped.
 */
class ICustomizableTextObjectImporter
{
public:
	virtual ~ICustomizableTextObjectImporter() = default;

	/** Import the supplied property text into CreatedObject. Returns true on success. */
	virtual bool ImportObjectProperties(UObject* CreatedObject, const TCHAR* PropText, FFeedbackContext* Warn, FObjectInstancingGraph* InstanceGraph) = 0;
};

/** Registers (or clears, with nullptr) the active object-text importer. Called by UnrealEd at startup. */
COREUOBJECT_API void SetCustomizableTextObjectImporter(ICustomizableTextObjectImporter* InImporter);
COREUOBJECT_API ICustomizableTextObjectImporter* GetCustomizableTextObjectImporter();

#endif // WITH_EDITOR
