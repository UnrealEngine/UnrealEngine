// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once
#include "Compiler/Legacy/VerseLegacyPrelude.h"
//         Name               | RequiredChildren | Precedence | ESupportsManyChildren | EChildDeletionBehavior | IsCAtom | EDefaultAuxPlacement
#define VERSE_ENUM_VSTNODES(DECL_NODE) \
DECL_NODE( Project            , 0                , 0          , Anywhere              , Default             , false     , Prefix     )\
DECL_NODE( Package            , 0                , 0          , Anywhere              , Default             , false     , Prefix     )\
DECL_NODE( Module             , 0                , 0          , Anywhere              , Default             , false     , Prefix     )\
DECL_NODE( Snippet            , 0                , 0          , Anywhere              , Default             , false     , Prefix     )\
DECL_NODE( Assignment         , 2                , 110        , Nowhere               , Default             , false     , Prefix     )\
DECL_NODE( TypeSpec           , 2                , 120        , Nowhere               , Default             , false     , Prefix     )\
DECL_NODE( BinaryOpLogicalOr  , 2                , 130        , Anywhere              , Default             , false     , Prefix     )\
DECL_NODE( BinaryOpLogicalAnd , 2                , 140        , Anywhere              , Default             , false     , Prefix     )\
DECL_NODE( PrefixOpLogicalNot , 1                , 150        , Nowhere               , Default             , false     , Prefix     )\
DECL_NODE( BinaryOpCompare    , 2                , 160        , Nowhere               , Default             , false     , Prefix     )\
DECL_NODE( BinaryOpArrow      , 2                , 170        , Nowhere               , Default             , false     , Prefix     )\
DECL_NODE( BinaryOpAddSub     , 2                , 180        , Anywhere              , Default             , false     , Prefix     )\
DECL_NODE( BinaryOpMulDivInfix, 2                , 190        , Anywhere              , Default             , false     , Prefix     )\
DECL_NODE( BinaryOpRange      , 2                , 200        , Nowhere               , Default             , false     , Prefix     )\
DECL_NODE( PrePostCall        , 2                , 210        , Anywhere              , Delete              , false     , Postfix    )\
DECL_NODE( Identifier         , 0                , INT32_MAX  , Nowhere               , CreatePlaceholder   , true      , Postfix    )\
DECL_NODE( Operator           , 0                , INT32_MAX  , Nowhere               , Default             , true      , Prefix     )\
DECL_NODE( FlowIf             , 1                , INT32_MAX  , TrailingOnly          , Default             , false     , Prefix     )\
DECL_NODE( IntLiteral         , 0                , INT32_MAX  , Nowhere               , Default             , true      , Prefix     )\
DECL_NODE( FloatLiteral       , 0                , INT32_MAX  , Nowhere               , Default             , true      , Prefix     )\
DECL_NODE( CharLiteral        , 0                , INT32_MAX  , Nowhere               , Default             , true      , Prefix     )\
DECL_NODE( StringLiteral      , 0                , INT32_MAX  , Nowhere               , Default             , true      , Prefix     )\
DECL_NODE( PathLiteral        , 0                , INT32_MAX  , Nowhere               , Default             , true      , Prefix     )\
DECL_NODE( Interpolant        , 1                , INT32_MAX  , Nowhere               , Default             , false     , Prefix     )\
DECL_NODE( InterpolatedString , 1                , INT32_MAX  , Anywhere              , Default             , false     , Prefix     )\
DECL_NODE( Lambda             , 2                , INT32_MAX  , Nowhere               , Default             , false     , Prefix     )\
DECL_NODE( Control            , 1                , INT32_MAX  , Nowhere               , Default             , false     , Prefix     )\
DECL_NODE( Macro              , 0                , INT32_MAX  , Anywhere              , Default             , false     , Prefix     )\
DECL_NODE( Clause             , 0                , INT32_MAX  , Anywhere              , Default             , false     , Prefix     )\
DECL_NODE( Parens             , 0                , INT32_MAX  , Anywhere              , Default             , false     , Prefix     )\
DECL_NODE( Commas             , 0                , INT32_MAX  , Anywhere              , Default             , false     , Prefix     )\
DECL_NODE( Placeholder        , 0                , INT32_MAX  , Nowhere               , Default             , true      , Prefix     )\
DECL_NODE( ParseError         , 0                , INT32_MAX  , Anywhere              , Default             , false     , Prefix     )\
DECL_NODE( Escape             , 1                , INT32_MAX  , Nowhere               , Default             , false     , Prefix     )\
DECL_NODE( Comment            , 0                , INT32_MAX  , Nowhere               , Default             , true      , Prefix     )\
DECL_NODE( Where              , 2                , 100        , Anywhere              , Default             , false     , Prefix     )\
DECL_NODE( Mutation           , 1                , INT32_MAX  , Nowhere               , Default             , false     , None       )\
DECL_NODE( Definition         , 2                , 110        , Nowhere               , Default             , false     , Prefix     )\
DECL_NODE( Markup             , 1                , INT32_MAX  , Anywhere              , Default             , false     , Prefix     )\
DECL_NODE( MarkupTag          , 1                , INT32_MAX  , Nowhere               , Default             , false     , Prefix     )
