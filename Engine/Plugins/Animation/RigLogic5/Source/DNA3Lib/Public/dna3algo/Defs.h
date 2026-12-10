// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// DLL_ATTRIBUTE_IS_VISIBILITY distinguishes the two export mechanisms: a visibility attribute, which
// merely widens the linkage of something the translation unit already emits, and dllexport/dllimport,
// which names an entity in the import/export table. They attach to opposite halves of an explicit
// template instantiation, so the mechanism has to be visible to the macros below.
// The DLL_ATTRIBUTE_ON_* facts come in pairs, one pair per construct that offers two places for the
// attribute, and the compiler honours one place of each pair: a class offers its type and its members
// (ON_TYPE / ON_MEMBER); an explicit class-template instantiation offers its definition and the
// template's members (ON_INSTANTIATION / ON_TEMPLATE_MEMBER) - the definition reaches the members on
// the MS ABI alone, gcc and clang ignore it there under the attribute spelling, and under declspec with
// the Itanium ABI it reaches nothing once the extern declaration precedes it. A construct with one
// place (a free function, a function-template instantiation) has no fact. Under visibility the
// instantiation declaration carries the attribute, so both halves of that pair are 0.
#if defined(FORCE_DLL_ATTRIBUTE_EXPORT_IMPORT)
    #define DLL_EXPORT __attribute__((dllexport))
    #define DLL_IMPORT __attribute__((dllimport))
    #define DLL_ATTRIBUTE_IS_VISIBILITY 0
    #define DLL_ATTRIBUTE_ON_TYPE 1
    #define DLL_ATTRIBUTE_ON_MEMBER 0
    #define DLL_ATTRIBUTE_ON_INSTANTIATION 0
    #define DLL_ATTRIBUTE_ON_TEMPLATE_MEMBER 1
#elif defined(FORCE_DLL_DECLSPEC_EXPORT_IMPORT)
    #define DLL_EXPORT __declspec(dllexport)
    #define DLL_IMPORT __declspec(dllimport)
    #define DLL_ATTRIBUTE_IS_VISIBILITY 0
    #if defined(_MSC_VER)
        #define DLL_ATTRIBUTE_ON_TYPE 0
        #define DLL_ATTRIBUTE_ON_MEMBER 1
        #define DLL_ATTRIBUTE_ON_INSTANTIATION 1
        #define DLL_ATTRIBUTE_ON_TEMPLATE_MEMBER 0
    #else
        #define DLL_ATTRIBUTE_ON_TYPE 1
        #define DLL_ATTRIBUTE_ON_MEMBER 0
        #define DLL_ATTRIBUTE_ON_INSTANTIATION 0
        #define DLL_ATTRIBUTE_ON_TEMPLATE_MEMBER 1
    #endif
#elif defined(FORCE_DLL_VISIBILITY_EXPORT_IMPORT)
    #define DLL_EXPORT __attribute__((visibility("default")))
    #define DLL_IMPORT DLL_EXPORT
    #define DLL_ATTRIBUTE_IS_VISIBILITY 1
    #define DLL_ATTRIBUTE_ON_TYPE 1
    #define DLL_ATTRIBUTE_ON_MEMBER 1
    #define DLL_ATTRIBUTE_ON_INSTANTIATION 0
    #define DLL_ATTRIBUTE_ON_TEMPLATE_MEMBER 0
#else
    #if defined(_WIN32) || defined(__CYGWIN__)
        #if defined(__GNUC__)
            #define DLL_EXPORT __attribute__((dllexport))
            #define DLL_IMPORT __attribute__((dllimport))
            #define DLL_ATTRIBUTE_IS_VISIBILITY 0
            #define DLL_ATTRIBUTE_ON_TYPE 1
            #define DLL_ATTRIBUTE_ON_MEMBER 0
            #define DLL_ATTRIBUTE_ON_INSTANTIATION 0
            #define DLL_ATTRIBUTE_ON_TEMPLATE_MEMBER 1
        #else
            #define DLL_EXPORT __declspec(dllexport)
            #define DLL_IMPORT __declspec(dllimport)
            #define DLL_ATTRIBUTE_IS_VISIBILITY 0
            #define DLL_ATTRIBUTE_ON_TYPE 0
            #define DLL_ATTRIBUTE_ON_MEMBER 1
            #define DLL_ATTRIBUTE_ON_INSTANTIATION 1
            #define DLL_ATTRIBUTE_ON_TEMPLATE_MEMBER 0
        #endif
    #elif defined(__GNUC__)
        #define DLL_EXPORT __attribute__((visibility("default")))
        #define DLL_IMPORT DLL_EXPORT
        #define DLL_ATTRIBUTE_IS_VISIBILITY 1
        #define DLL_ATTRIBUTE_ON_TYPE 1
        #define DLL_ATTRIBUTE_ON_MEMBER 1
        #define DLL_ATTRIBUTE_ON_INSTANTIATION 0
        #define DLL_ATTRIBUTE_ON_TEMPLATE_MEMBER 0
    #else
        #define DLL_EXPORT
        #define DLL_IMPORT
        #define DLL_ATTRIBUTE_IS_VISIBILITY 0
        #define DLL_ATTRIBUTE_ON_TYPE 0
        #define DLL_ATTRIBUTE_ON_MEMBER 0
        #define DLL_ATTRIBUTE_ON_INSTANTIATION 0
        #define DLL_ATTRIBUTE_ON_TEMPLATE_MEMBER 0
    #endif
#endif

#if defined(DNA3ALGO_BUILD_SHARED)
    // Build shared library
    #define DNA3ALGO_API DLL_EXPORT
#elif defined(DNA3ALGO_SHARED)
    // Use shared library
    #define DNA3ALGO_API DLL_IMPORT
#else
    // Build or use static library
    #define DNA3ALGO_API
#endif

// A class definition and its members, for a class whose vtable and typeinfo have to cross the
// boundary. Spell both halves; whichever one would conflict on the target ABI expands to nothing.
//   class DNA3ALGO_API_TYPE TClass {
//       DNA3ALGO_API_MEMBER void method();
//   };
#if DLL_ATTRIBUTE_ON_TYPE
    #define DNA3ALGO_API_TYPE DNA3ALGO_API
#else
    #define DNA3ALGO_API_TYPE
#endif

#if DLL_ATTRIBUTE_ON_MEMBER
    #define DNA3ALGO_API_MEMBER DNA3ALGO_API
#else
    #define DNA3ALGO_API_MEMBER
#endif

// The halves of an explicit template instantiation. Spell them all; the mechanism decides which carry
// the attribute. A visibility attribute goes on the declaration, since that is what tells consumers
// the instantiation is external and default-visible, and on the definition it would come too late.
// dllexport goes on the definition, and is ill-formed on a declaration. dllimport is legal on the
// declaration and is what a consumer needs, so the declaration carries it when consuming a shared
// library. A function-template instantiation definition carries dllexport under both spellings. A
// class-template instantiation definition carries it only where it reaches the members; elsewhere the
// library's own translation units export every member function through the member form, in-class
// bodies included, since a dllimport consumer imports them instead of instantiating them. The member
// form reaches member functions only, so an exported class-template instantiation must have no virtual
// functions; a member template and a defaulted or deleted member, which the user instantiates, carry
// nothing.
//   extern template class DNA3ALGO_API_TEMPLATE_DECL TClass<...>;          // header
//   template class DNA3ALGO_API_TEMPLATE_CLASS_DEFN TClass<...>;           // one .cpp
//   template<class T> class TClass {
//       DNA3ALGO_API_TEMPLATE_MEMBER TClass() : image_{} {}
//       DNA3ALGO_API_TEMPLATE_MEMBER void method();                        // defined in that .cpp
//   };
//   extern template DNA3ALGO_API_TEMPLATE_DECL void function<...>(...);    // header
//   template DNA3ALGO_API_TEMPLATE_FUNCTION_DEFN void function<...>(...);  // one .cpp
#if DLL_ATTRIBUTE_IS_VISIBILITY || (defined(DNA3ALGO_SHARED) && !defined(DNA3ALGO_BUILD_SHARED))
    #define DNA3ALGO_API_TEMPLATE_DECL DNA3ALGO_API
#else
    #define DNA3ALGO_API_TEMPLATE_DECL
#endif

#if DLL_ATTRIBUTE_ON_INSTANTIATION
    #define DNA3ALGO_API_TEMPLATE_CLASS_DEFN DNA3ALGO_API
#else
    #define DNA3ALGO_API_TEMPLATE_CLASS_DEFN
#endif

#if DLL_ATTRIBUTE_IS_VISIBILITY
    #define DNA3ALGO_API_TEMPLATE_FUNCTION_DEFN
#else
    #define DNA3ALGO_API_TEMPLATE_FUNCTION_DEFN DNA3ALGO_API
#endif

#if DLL_ATTRIBUTE_ON_TEMPLATE_MEMBER && defined(DNA3ALGO_BUILD_SHARED)
    #define DNA3ALGO_API_TEMPLATE_MEMBER DNA3ALGO_API
#else
    #define DNA3ALGO_API_TEMPLATE_MEMBER
#endif
