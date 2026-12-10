// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The non-dllexport export annotations, on a non-Windows target: default and
// protected visibility, and type_visibility, all export the type; hidden
// visibility does not.

// RUN: clang++ --target=x86_64-unknown-linux-gnu -fsyntax-only -Wunreal-engine-symbol-export -Xclang -verify %s

// expected-warning@+1 {{should not be exported; export its individual members instead}}
class __attribute__((visibility("default"))) DefaultVis { public: void M(); };

// expected-warning@+1 {{should not be exported; export its individual members instead}}
class __attribute__((visibility("protected"))) ProtectedVis { public: void M(); };

// expected-warning@+1 {{should not be exported; export its individual members instead}}
class __attribute__((type_visibility("default"))) TypeVis { public: void M(); };

// Hidden visibility is not an export: no warning.
class __attribute__((visibility("hidden"))) HiddenVis { public: void M(); };
