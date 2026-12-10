// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Generic;
using EpicGames.UHT.Verse.Tables;
using EpicGames.UHT.Verse.Tokenizer;
using EpicGames.UHT.Verse.Types;

namespace EpicGames.UHT.Verse.Parsers;

/// <summary>
/// The parsed left side of a definition along with any attributes and comments that preceded it.
///
///		@attribute
///		var&lt;var_specifiers&gt; (qualifier:)Name&lt;specifiers&gt;(parameters)&lt;effects&gt;:type = value
///		(receiver:type).Name&lt;specifiers&gt;(parameters)&lt;effects&gt;:type = value
/// </summary>
/// <remarks>
/// Construct a new header
/// </remarks>
/// <param name="lineNumber">Line number of the start of the definition</param>
public sealed class UhtVerseDefinitionHeader(int lineNumber)
{

	/// <summary>
	/// Line number of the start of the definition
	/// </summary>
	public int LineNumber { get; } = lineNumber;

	/// <summary>
	/// Comments preceding the definition
	/// </summary>
	public List<string> Comments { get; } = [];

	/// <summary>
	/// Prefix attributes
	/// </summary>
	public List<UhtVerseAttribute> Attributes { get; } = [];

	/// <summary>
	/// True if the definition started with "var"
	/// </summary>
	public bool IsVar { get; set; } = false;

	/// <summary>
	/// True if the definition included "live"
	/// </summary>
	public bool IsLive { get; set; } = false;

	/// <summary>
	/// Specifiers following "var"
	/// </summary>
	public List<UhtVerseSpecifier> VarSpecifiers { get; } = [];

	/// <summary>
	/// Optional qualifier from the (qualifier:)Name syntax
	/// </summary>
	public string? Qualifier { get; set; } = null;

	/// <summary>
	/// Receiver of an extension method
	/// </summary>
	public UhtVerseParameter? Receiver { get; set; } = null;

	/// <summary>
	/// Name of the definition
	/// </summary>
	public string Name { get; set; } = "";

	/// <summary>
	/// Line number of the name
	/// </summary>
	public int NameLineNumber { get; set; } = lineNumber;

	/// <summary>
	/// Specifiers following the name
	/// </summary>
	public List<UhtVerseSpecifier> NameSpecifiers { get; } = [];

	/// <summary>
	/// Parameters if the name was followed by a parameter list
	/// </summary>
	[System.Diagnostics.CodeAnalysis.SuppressMessage("Usage", "CA2227:Collection properties should be read only", Justification = "The parser assigns the list it parses, and it stays null when the name has no parameter list")]
	public List<UhtVerseParameter>? Parameters { get; set; } = null;

	/// <summary>
	/// Specifiers following the parameters
	/// </summary>
	public List<UhtVerseSpecifier> EffectSpecifiers { get; } = [];

	/// <summary>
	/// Type following the ':'
	/// </summary>
	public UhtVerseExpression? Type { get; set; } = null;

	/// <summary>
	/// Definition operator ("=" or ":=")
	/// </summary>
	public string? DefineOperator { get; set; } = null;
}

/// <summary>
/// Current state of the parser while parsing the contents of a block
/// </summary>
/// <remarks>
/// Construct a new scope
/// </remarks>
/// <param name="fileParser">File parser</param>
/// <param name="scopeType">Type receiving the definitions</param>
/// <param name="block">Block being parsed</param>
/// <param name="keywordTableName">Name of the keyword table</param>
public sealed class UhtVerseParsingScope(UhtVerseFileParser fileParser, UhtVerseType scopeType, UhtVerseBlock block, string keywordTableName)
{

	/// <summary>
	/// File parser
	/// </summary>
	public UhtVerseFileParser FileParser { get; } = fileParser;

	/// <summary>
	/// Token reader
	/// </summary>
	public IUhtVerseTokenReader TokenReader => FileParser.TokenReader;

	/// <summary>
	/// Type that receives the definitions being parsed
	/// </summary>
	public UhtVerseType ScopeType { get; } = scopeType;

	/// <summary>
	/// Block being parsed
	/// </summary>
	public UhtVerseBlock Block { get; } = block;

	/// <summary>
	/// Name of the keyword table for the scope
	/// </summary>
	public string KeywordTableName { get; } = keywordTableName;

	/// <summary>
	/// Keyword table for the scope
	/// </summary>
	public UhtVerseKeywordTable KeywordTable { get; } = fileParser.Tables.KeywordTables.Get(keywordTableName);

	/// <summary>
	/// Initialize a newly created type from the definition header and add it to the scope.  Name specifiers are applied
	/// using the definition specifier table.
	/// </summary>
	/// <param name="type">Type being initialized</param>
	/// <param name="header">Parsed definition header</param>
	public void AddType(UhtVerseType type, UhtVerseDefinitionHeader header)
	{
		type.Qualifier = header.Qualifier;
		type.Comments.AddRange(header.Comments);
		type.Attributes.AddRange(header.Attributes);
		type.Specifiers.AddRange(header.NameSpecifiers);
		FileParser.Tables.ApplySpecifiers(type, UhtVerseTableNames.Definition, type.Specifiers);
		FileParser.AddChild(ScopeType, type);
	}
}
