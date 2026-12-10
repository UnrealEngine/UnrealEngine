// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Globalization;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;

namespace UnrealToolbox.Plugins.UnrealOnboard;

enum BoardingPassParameterType
{
	ComboBox,
	Checkbox,
	String,
	Password,
	Number,
	Email,
}

[JsonPolymorphic(TypeDiscriminatorPropertyName = "type")]
[JsonDerivedType(typeof(ParameterText), "string")]
[JsonDerivedType(typeof(ParameterNumber), "number")]
[JsonDerivedType(typeof(ParameterBoolean), "boolean")]
abstract record BoardingPassParameterValue
{
	public sealed override string ToString() => nameof(BoardingPassParameterValue);
}

sealed record ParameterText(string Value) : BoardingPassParameterValue;
sealed record ParameterNumber(double Value) : BoardingPassParameterValue;
sealed record ParameterBoolean(bool Value) : BoardingPassParameterValue;

sealed record BoardingPassParameterOption(BoardingPassParameterValue? Value, string? Label, bool Disabled = false)
{
	public bool IsDivider => Value == null;
}

sealed record BoardingPassParameter(
	string Argument,
	BoardingPassParameterType Type,
	string Label,
	string? Description,
	bool Required,
	bool ShowInUrl,
	BoardingPassParameterValue? Default,
	IReadOnlyList<BoardingPassParameterOption> Options,
	bool FreeInput)
{
	public const string UnsupportedPasswordMessage = "Password parameters are not supported by Unreal Onboard. The deploy tool cannot receive them securely.";

	public bool IsSecret => Type == BoardingPassParameterType.Password;

	public string? Validate(BoardingPassParameterValue? value)
	{
		if (IsSecret)
		{
			return UnsupportedPasswordMessage;
		}
		if (value == null || (value is ParameterText { Value.Length: 0 }
			&& Type is BoardingPassParameterType.String or BoardingPassParameterType.Password or BoardingPassParameterType.Email))
		{
			return Required ? "Enter a value." : null;
		}
		if (value is ParameterText text && text.Value.Contains('\0', StringComparison.Ordinal))
		{
			return "The value cannot contain a null character.";
		}
		return Type switch
		{
			BoardingPassParameterType.Checkbox => value is ParameterBoolean ? null : "Choose a checkbox value.",
			BoardingPassParameterType.Number => value is ParameterNumber number && double.IsFinite(number.Value) ? null : "Enter a finite number.",
			BoardingPassParameterType.String or BoardingPassParameterType.Password => value is ParameterText ? null : "Enter text.",
			BoardingPassParameterType.Email => value is ParameterText email && IsEmail(email.Value) ? null : "Enter a valid email address.",
			BoardingPassParameterType.ComboBox => value is not ParameterText and not ParameterNumber || value is ParameterNumber optionNumber && !double.IsFinite(optionNumber.Value)
				? "Choose a text or number option."
				: FreeInput || Options.Any(option => !option.Disabled && option.Value == value) ? null : "Choose an enabled option.",
			_ => "This parameter type is not supported.",
		};
	}

	static bool IsEmail(string value)
	{
		try
		{
			return Regex.IsMatch(value, @"^[^\s@]+@[^\s@]+\.[^\s@]+$", RegexOptions.CultureInvariant | RegexOptions.NonBacktracking, TimeSpan.FromMilliseconds(100));
		}
		catch (RegexMatchTimeoutException)
		{
			return false;
		}
	}
}

/// <summary>Ticket parameter definitions, defaults, confirmed input and deploy argument serialization.</summary>
sealed class BoardingPassParameters
{
	const string ContextPrefix = "deploy.parameter.";
	static readonly HashSet<string> s_reservedArguments = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
	{
		"--ticket", "--root", "--port", "--user", "--client",
	};

	public static BoardingPassParameters Empty { get; } = new BoardingPassParameters(Array.Empty<BoardingPassParameter>());
	public IReadOnlyList<BoardingPassParameter> Definitions { get; }

	BoardingPassParameters(IReadOnlyList<BoardingPassParameter> definitions) => Definitions = definitions;

	public static BoardingPassParameters Parse(JsonElement root)
	{
		if (root.ValueKind != JsonValueKind.Object)
		{
			throw Invalid("parameters", "Expected a boarding-pass object.");
		}
		if (root.EnumerateObject().Count(property => property.Name == "parameters") > 1)
		{
			throw Invalid("parameters", "Declare the parameters object only once.");
		}
		if (!root.TryGetProperty("parameters", out JsonElement parameters))
		{
			return Empty;
		}
		if (parameters.ValueKind != JsonValueKind.Object)
		{
			throw Invalid("parameters", "Expected an object containing parameter definitions.");
		}
		List<BoardingPassParameter> definitions = new List<BoardingPassParameter>();
		HashSet<string> arguments = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
		foreach (JsonProperty property in parameters.EnumerateObject())
		{
			string argument = property.Name;
			if (string.IsNullOrWhiteSpace(argument) || argument.Any(character => char.IsWhiteSpace(character) || char.IsControl(character) || character == '=')
				|| s_reservedArguments.Contains("--" + argument.TrimStart('-')) || !arguments.Add(argument))
			{
				throw Invalid(argument, "Use a unique argument without whitespace, control characters or '=' that does not replace ticket, root, port, user or client.");
			}
			JsonElement definition = property.Value;
			if (definition.ValueKind != JsonValueKind.Object)
			{
				throw Invalid(argument, "Expected a parameter definition object.");
			}
			if (definition.EnumerateObject().GroupBy(field => field.Name, StringComparer.Ordinal).Any(group => group.Count() > 1))
			{
				throw Invalid(argument, "Declare each definition field only once.");
			}
			string typeName = ReadString(definition, "type", argument, required: true)!;
			BoardingPassParameterType type = typeName switch
			{
				"combobox" => BoardingPassParameterType.ComboBox,
				"checkbox" => BoardingPassParameterType.Checkbox,
				"string" => BoardingPassParameterType.String,
				"password" => throw Invalid(argument, BoardingPassParameter.UnsupportedPasswordMessage),
				"number" => BoardingPassParameterType.Number,
				"email" => BoardingPassParameterType.Email,
				_ => throw Invalid(argument, "Use combobox, checkbox, string, number or email."),
			};
			string label = ReadString(definition, "label", argument, required: true)!;
			string? description = ReadString(definition, "description", argument);
			bool required = ReadBoolean(definition, "required", argument);
			bool showInUrl = ReadBoolean(definition, "showInUrl", argument);
			bool freeInput = ReadBoolean(definition, "freeInput", argument);
			IReadOnlyList<BoardingPassParameterOption> options = type == BoardingPassParameterType.ComboBox
				? ReadOptions(definition, argument) : Array.Empty<BoardingPassParameterOption>();
			BoardingPassParameterValue? defaultValue = definition.TryGetProperty("default", out JsonElement value)
				? ReadValue(value, argument)
				: type switch
				{
					BoardingPassParameterType.Checkbox => new ParameterBoolean(false),
					BoardingPassParameterType.Number => new ParameterNumber(0),
					_ => null,
				};
			BoardingPassParameter parsed = new BoardingPassParameter(argument, type, label, description, required, showInUrl, defaultValue, options, freeInput);
			// A required field without a default is valid to define and must be filled before execution.
			BoardingPassParameter optional = parsed with { Required = false };
			bool needsReplacement = defaultValue is ParameterText template && template.Value.Contains("$(", StringComparison.Ordinal)
				&& type is BoardingPassParameterType.String or BoardingPassParameterType.Email or BoardingPassParameterType.ComboBox;
			if (defaultValue != null && !needsReplacement && optional.Validate(defaultValue) is string error)
			{
				throw Invalid(argument, "Invalid default. " + error);
			}
			definitions.Add(parsed);
		}
		return new BoardingPassParameters(definitions.AsReadOnly());
	}

	public IReadOnlyDictionary<string, BoardingPassParameterValue?> CreateValues(IReadOnlyDictionary<string, string?>? replacements = null)
	{
		Dictionary<string, BoardingPassParameterValue?> values = new Dictionary<string, BoardingPassParameterValue?>(StringComparer.Ordinal);
		foreach (BoardingPassParameter definition in Definitions)
		{
			BoardingPassParameterValue? value = definition.Default;
			if (value is ParameterText text && replacements != null)
			{
				value = new ParameterText(Regex.Replace(text.Value, @"\$\(([^\s)]+)\)", match =>
					replacements.TryGetValue(match.Groups[1].Value, out string? replacement) && replacement != null ? replacement : match.Value));
			}
			values.Add(definition.Argument, value);
		}
		return values;
	}

	/// <summary>Validates and freezes all reviewed values.</summary>
	public void Confirm(IFlightPlanContext context, IReadOnlyDictionary<string, BoardingPassParameterValue?> values)
	{
		foreach (string argument in values.Keys)
		{
			if (!Definitions.Any(definition => definition.Argument == argument))
			{
				throw Invalid(argument, "This argument is not declared by the boarding pass.");
			}
		}
		foreach (BoardingPassParameter definition in Definitions)
		{
			BoardingPassParameterValue? value = values.GetValueOrDefault(definition.Argument, definition.Default);
			if (definition.Validate(value) is string error)
			{
				throw Invalid(definition.Argument, error);
			}
		}
		foreach (BoardingPassParameter definition in Definitions)
		{
			ParameterSelection selection = new ParameterSelection(values.GetValueOrDefault(definition.Argument, definition.Default));
			if (definition.IsSecret)
			{
				context.SetEphemeral(ContextPrefix + definition.Argument, selection);
			}
			else
			{
				context.Set(ContextPrefix + definition.Argument, selection);
			}
		}
	}

	/// <summary>Restores recognized nonsecret selections, preserving explicit null separately from an absent key.</summary>
	public IReadOnlyDictionary<string, BoardingPassParameterValue?> ReadConfirmedValues(IReadOnlyFlightPlanContext context)
	{
		Dictionary<string, BoardingPassParameterValue?> values = new Dictionary<string, BoardingPassParameterValue?>(StringComparer.Ordinal);
		IReadOnlyDictionary<string, JsonNode> snapshot = context.Snapshot();
		foreach (BoardingPassParameter definition in Definitions.Where(definition => !definition.IsSecret))
		{
			if (snapshot.TryGetValue(ContextPrefix + definition.Argument, out JsonNode? node))
			{
				ParameterSelection? selection = node.Deserialize<ParameterSelection>(UnrealOnboardJson.Options);
				if (selection != null)
				{
					values.Add(definition.Argument, selection.Value);
				}
			}
		}
		return values;
	}

	public IReadOnlyList<string> BuildArguments(IReadOnlyFlightPlanContext context)
	{
		List<string> arguments = new List<string>();
		foreach (BoardingPassParameter definition in Definitions)
		{
			BoardingPassParameterValue? value = ReadConfirmed(context, definition);
			if (definition.Validate(value) is string error)
			{
				throw Invalid(definition.Argument, error);
			}
			string? serialized = value switch
			{
				ParameterText text => text.Value,
				ParameterNumber number => number.Value.ToString("R", CultureInfo.InvariantCulture),
				ParameterBoolean boolean => boolean.Value ? "true" : "false",
				_ => null,
			};
			if (serialized != null)
			{
				arguments.Add($"{definition.Argument}={serialized}");
			}
		}
		return arguments;
	}

	public IReadOnlyList<string> GetSecrets(IReadOnlyFlightPlanContext context) => Definitions
		.Where(definition => definition.IsSecret)
		.Select(definition => ReadConfirmed(context, definition))
		.OfType<ParameterText>()
		.Select(value => value.Value)
		.Where(value => value.Length > 0)
		.Distinct(StringComparer.Ordinal)
		.OrderByDescending(value => value.Length)
		.ToArray();

	internal static BoardingPassParameterValue? ReadConfirmed(IReadOnlyFlightPlanContext context, BoardingPassParameter definition)
	{
		ParameterSelection? selection = context.Get<ParameterSelection>(ContextPrefix + definition.Argument);
		return selection == null ? definition.Default : selection.Value;
	}

	static IReadOnlyList<BoardingPassParameterOption> ReadOptions(JsonElement definition, string argument)
	{
		if (!definition.TryGetProperty("options", out JsonElement options) || options.ValueKind != JsonValueKind.Array)
		{
			throw Invalid(argument, "A combobox needs an options array.");
		}
		List<BoardingPassParameterOption> parsed = new List<BoardingPassParameterOption>();
		foreach (JsonElement option in options.EnumerateArray())
		{
			if (option.ValueKind != JsonValueKind.Object)
			{
				throw Invalid(argument, "Each option must be an object.");
			}
			if (ReadBoolean(option, "divider", argument))
			{
				parsed.Add(new BoardingPassParameterOption(null, null));
				continue;
			}
			if (!option.TryGetProperty("value", out JsonElement rawValue))
			{
				throw Invalid(argument, "Each selectable option needs a value.");
			}
			BoardingPassParameterValue? value = ReadValue(rawValue, argument);
			if (value is not ParameterText and not ParameterNumber)
			{
				throw Invalid(argument, "Option values must be text or numbers.");
			}
			parsed.Add(new BoardingPassParameterOption(value, ReadString(option, "label", argument, required: true), ReadBoolean(option, "disabled", argument)));
		}
		return parsed.AsReadOnly();
	}

	static BoardingPassParameterValue? ReadValue(JsonElement value, string argument) => value.ValueKind switch
	{
		JsonValueKind.String => new ParameterText(value.GetString()!),
		JsonValueKind.Number when value.TryGetDouble(out double number) && double.IsFinite(number) => new ParameterNumber(number),
		JsonValueKind.True => new ParameterBoolean(true),
		JsonValueKind.False => new ParameterBoolean(false),
		JsonValueKind.Null => null,
		_ => throw Invalid(argument, "Use a text, boolean or finite number value."),
	};

	static string? ReadString(JsonElement definition, string name, string argument, bool required = false)
	{
		if (!definition.TryGetProperty(name, out JsonElement value) && !required)
		{
			return null;
		}
		if (value.ValueKind != JsonValueKind.String)
		{
			throw Invalid(argument, $"The {name} field must be text.");
		}
		return value.GetString();
	}

	static bool ReadBoolean(JsonElement definition, string name, string argument)
	{
		if (!definition.TryGetProperty(name, out JsonElement value))
		{
			return false;
		}
		if (value.ValueKind is not JsonValueKind.True and not JsonValueKind.False)
		{
			throw Invalid(argument, $"The {name} field must be a boolean.");
		}
		return value.GetBoolean();
	}

	static BoardingPassParameterException Invalid(string argument, string message) => new BoardingPassParameterException(argument, message);

	sealed record ParameterSelection(BoardingPassParameterValue? Value);
}

sealed class BoardingPassParameterException : Exception
{
	public string Argument { get; }
	public BoardingPassParameterException(string argument, string message)
		: base($"Boarding-pass parameter '{argument}': {message}") => Argument = argument;
}
