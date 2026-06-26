// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

void SaveDefaultPlatformFile();
void UsePlatformFileStubIfRequired();
void UseDefaultPlatformFile();

void SetProjectNameAndDirectory();

void InitAllThreadPoolsEx(bool bMultiThreaded);

void InitStats();

void PreInitPreStartup(bool bMultithreaded);
void PreInitPostStartup();

void InitAll(bool bAllowLogging, bool bMultithreaded);

void CleanupLocalization();
void CleanupAll();