// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "Compiler/Legacy/VerseLegacyPrelude.h"

#include "Compiler/Legacy/SourceProject/SourceProject.h"

namespace VerseLegacy
{

/**
 * A source snippet in memory
 **/
class CSourceDataSnippet : public ISourceSnippet
{
public:
    CSourceDataSnippet(CUTF8String&& Path, CUTF8String&& Text)
        : _Path(Move(Path))
        , _Text(Move(Text))
    {}

    //~ Begin ISourceSnippet interface
    virtual CUTF8String GetPath() const override { return _Path; }
    virtual void SetPath(const CUTF8String& Path) override { _Path = Path; }
    virtual bool IsInMemoryOnly() const override {return true;}
    virtual TOptional<CUTF8String> GetText() const override { return _Text; }
    virtual TOptional<VerseLegacy::Verse::Vst::TNodeRef<VerseLegacy::Verse::Vst::Snippet>> GetVst() const override { return _Vst; }
    virtual void SetVst(VerseLegacy::Verse::Vst::TNodeRef<VerseLegacy::Verse::Vst::Snippet> Snippet) override { _Vst = Snippet; }
    // The text never changes after construction, so a VST parsed from it stays valid; only a rename can stale it.
    virtual bool IsSnippetValid(VerseLegacy::Verse::Vst::Snippet& Snippet) const override { return Snippet.GetSnippetPath() == _Path; }
    //~ End ISourceSnippet interface

private:
    CUTF8String  _Path; // Original path of this snippet (usually on disk)
    CUTF8String  _Text; // UTF8 encoded content of this snippet

    TOptional<VerseLegacy::Verse::Vst::TNodeRef<VerseLegacy::Verse::Vst::Snippet>> _Vst;
};

/**
 * A source package in memory
 **/
class CSourceDataPackage : public CSourcePackage
{
public:

    CSourceDataPackage(const CUTF8String& Name, const CUTF8String& DirPath, const CSourcePackage::SSettings& Settings)
        : CSourcePackage(Name, TSRef<CSourceModule>::New(""))
        , _DirPath(DirPath)
    {
        _Settings = Settings;
    }

    AUTORTFM_ENABLE virtual const CUTF8String& GetDirPath() const override { return _DirPath; }
    AUTORTFM_ENABLE virtual EOrigin GetOrigin() const override { return EOrigin::Memory; }

private:

    CUTF8String _DirPath;    // The directory where the contained snippets will be saved
};

}