// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.Text.Json;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class BoardingPassParametersTests
	{
		internal const string Ticket = """
			{
			  "version": "v0.02",
			  "parameters": {
			    "--flavor": { "type": "combobox", "label": "Flavor", "options": [{ "value": "dev", "label": "Development" }, { "divider": true }, { "value": 2, "label": "Second" }, { "value": "old", "label": "Old", "disabled": true }], "default": "dev" },
			    "--extras": { "type": "checkbox", "label": "Extras" },
			    "--name": { "type": "string", "label": "Name", "description": "Workspace name", "default": "initial" },
			    "--count": { "type": "number", "label": "Count" },
			    "--email": { "type": "email", "label": "Email", "default": "user@example.test", "required": true }
			  }
			}
			""";

		static BoardingPassParameters Parse(string json)
		{
			using JsonDocument doc = JsonDocument.Parse(json);
			return BoardingPassParameters.Parse(doc.RootElement);
		}

		[Fact]
		public void Every_supported_wire_type_has_typed_metadata_and_defaults()
		{
			BoardingPassParameters parameters = Parse(Ticket);
			Assert.Equal(5, parameters.Definitions.Count);
			Assert.Equal(new[] { BoardingPassParameterType.ComboBox, BoardingPassParameterType.Checkbox, BoardingPassParameterType.String,
				BoardingPassParameterType.Number, BoardingPassParameterType.Email },
				System.Linq.Enumerable.Select(parameters.Definitions, parameter => parameter.Type));
			IReadOnlyDictionary<string, BoardingPassParameterValue?> values = parameters.CreateValues();
			Assert.Equal(new ParameterText("dev"), values["--flavor"]);
			Assert.Equal(new ParameterBoolean(false), values["--extras"]);
			Assert.Equal(new ParameterNumber(0), values["--count"]);
			Assert.True(parameters.Definitions[0].Options[1].IsDivider);
			Assert.True(parameters.Definitions[0].Options[3].Disabled);
			Assert.Equal("Workspace name", parameters.Definitions[2].Description);
			Assert.True(parameters.Definitions[4].Required);
		}

		[Fact]
		public void Defaults_and_confirmed_values_are_serialized_without_shell_quoting()
		{
			BoardingPassParameters parameters = Parse(Ticket);
			Dictionary<string, BoardingPassParameterValue?> values = new Dictionary<string, BoardingPassParameterValue?>(parameters.CreateValues())
			{
				["--flavor"] = new ParameterNumber(2),
				["--extras"] = new ParameterBoolean(true),
				["--name"] = new ParameterText("name with \"quotes\" & | ; $() \\"),
				["--count"] = new ParameterNumber(1.25),
			};
			FlightPlanContext context = new FlightPlanContext();
			parameters.Confirm(context, values);
			values["--name"] = new ParameterText("later edit");
			CultureInfo original = CultureInfo.CurrentCulture;
			try
			{
				CultureInfo.CurrentCulture = CultureInfo.GetCultureInfo("de-DE");
				Assert.Equal(new[] { "--flavor=2", "--extras=true", "--name=name with \"quotes\" & | ; $() \\", "--count=1.25", "--email=user@example.test" }, parameters.BuildArguments(context));
			}
			finally
			{
				CultureInfo.CurrentCulture = original;
			}
		}

		[Fact]
		public void A_checkbox_is_explicit_and_unset_optional_values_are_omitted()
		{
			BoardingPassParameters parameters = Parse(Ticket);
			Assert.Equal(new[] { "--flavor=dev", "--extras=false", "--name=initial", "--count=0", "--email=user@example.test" }, parameters.BuildArguments(new FlightPlanContext()));
		}

		[Fact]
		public void A_confirmed_false_checkbox_overrides_a_true_ticket_default()
		{
			BoardingPassParameters parameters = Parse("""{"parameters":{"--extras":{"type":"checkbox","label":"Extras","default":true}}}""");
			FlightPlanContext context = new FlightPlanContext();
			parameters.Confirm(context, new Dictionary<string, BoardingPassParameterValue?> { ["--extras"] = new ParameterBoolean(false) });
			Assert.Equal(new[] { "--extras=false" }, parameters.BuildArguments(context));
		}

		[Theory]
		[InlineData("name")]
		[InlineData("-name")]
		[InlineData("--name")]
		public void Literal_argument_keys_keep_the_declared_prefix(string argument)
		{
			string json = JsonSerializer.Serialize(new { parameters = new Dictionary<string, object> { [argument] = new { type = "string", label = "Name", @default = "chosen" } } });
			Assert.Equal(new[] { argument + "=chosen" }, Parse(json).BuildArguments(new FlightPlanContext()));
		}

		[Fact]
		public void A_nonobject_payload_has_a_safe_contract_diagnostic()
		{
			Assert.Throws<BoardingPassParameterException>(() => Parse("[]"));
		}

		[Fact]
		public void An_explicitly_cleared_value_does_not_restore_its_default()
		{
			BoardingPassParameters parameters = Parse(Ticket);
			FlightPlanContext context = new FlightPlanContext();
			parameters.Confirm(context, new Dictionary<string, BoardingPassParameterValue?> { ["--name"] = null });
			Assert.DoesNotContain(parameters.BuildArguments(context), argument => argument.StartsWith("--name=", StringComparison.Ordinal));
		}

		[Fact]
		public void Retry_restores_only_recognized_selections_and_preserves_explicit_null()
		{
			BoardingPassParameters parameters = Parse(Ticket);
			FlightPlanContext context = new FlightPlanContext();
			parameters.Confirm(context, new Dictionary<string, BoardingPassParameterValue?> { ["--name"] = null });
			context.Set("execution.result", "old-result");
			context.SetEphemeral("credential", "synthetic-private-value");
			IReadOnlyDictionary<string, BoardingPassParameterValue?> restored = parameters.ReadConfirmedValues(context.AsReadOnly());

			Assert.Equal(parameters.Definitions.Count, restored.Count);
			Assert.True(restored.ContainsKey("--name"));
			Assert.Null(restored["--name"]);
			Assert.False(restored.ContainsKey("execution.result"));
			Assert.False(restored.ContainsKey("credential"));
			Assert.Empty(parameters.ReadConfirmedValues(new FlightPlanContext().AsReadOnly()));
			FlightPlanContext retry = new FlightPlanContext();
			parameters.Confirm(retry, restored);
			Assert.Equal(parameters.BuildArguments(context.AsReadOnly()), parameters.BuildArguments(retry.AsReadOnly()));
		}

		[Fact]
		public void Retry_ignores_undeclared_and_ephemeral_parameter_values()
		{
			BoardingPassParameters parameters = Parse(Ticket);
			FlightPlanContext context = new FlightPlanContext();
			parameters.Confirm(context, parameters.CreateValues());
			context.SetEphemeral("deploy.parameter.--name", new { Value = new ParameterText("synthetic-private-value") });
			context.Set("deploy.parameter.--undeclared", new { Value = new ParameterText("old-input") });

			IReadOnlyDictionary<string, BoardingPassParameterValue?> restored = parameters.ReadConfirmedValues(context);
			Assert.False(restored.ContainsKey("--name"));
			Assert.False(restored.ContainsKey("--undeclared"));
			Assert.Equal(parameters.Definitions.Count - 1, restored.Count);
		}

		[Theory]
		[InlineData("{\"--x\":{\"type\":\"slider\",\"label\":\"X\"}}")]
		[InlineData("{\"--x\":{\"type\":\"number\",\"label\":\"X\",\"default\":\"wrong\"}}")]
		[InlineData("{\"--x\":{\"type\":\"checkbox\",\"label\":\"X\",\"default\":\"\"}}")]
		[InlineData("{\"--x\":{\"type\":\"combobox\",\"label\":\"X\"}}")]
		[InlineData("{\"--x\":{\"type\":\"string\",\"label\":false}}")]
		[InlineData("{\"--x\":{\"type\":\"password\",\"label\":\"X\",\"default\":\"synthetic-secret\"}}")]
		[InlineData("{\"--x\":{\"type\":\"password\",\"label\":\"X\",\"default\":\"synthetic-secret\",\"default\":\"\"}}")]
		public void Invalid_definitions_are_actionable_without_echoing_values(string definition)
		{
			BoardingPassParameterException error = Assert.Throws<BoardingPassParameterException>(() => Parse("{\"parameters\":" + definition + "}"));
			Assert.Equal("--x", error.Argument);
			Assert.Contains("--x", error.Message);
			Assert.DoesNotContain("synthetic-secret", error.ToString(), StringComparison.Ordinal);
		}

		[Theory]
		[InlineData("--ticket")]
		[InlineData("--ROOT")]
		[InlineData("--port")]
		[InlineData("--user")]
		[InlineData("--client")]
		[InlineData("--x=--root")]
		[InlineData("--x --root")]
		[InlineData("root")]
		[InlineData("-root")]
		public void Parameter_names_cannot_override_connection_or_split_arguments(string argument)
		{
			string json = JsonSerializer.Serialize(new { parameters = new Dictionary<string, object> { [argument] = new { type = "string", label = "X" } } });
			Assert.Throws<BoardingPassParameterException>(() => Parse(json));
		}

		[Fact]
		public void Required_invalid_and_disabled_values_fail_before_context_changes()
		{
			BoardingPassParameters parameters = Parse(Ticket);
			foreach (KeyValuePair<string, BoardingPassParameterValue?> invalid in new Dictionary<string, BoardingPassParameterValue?>
			{
				["--email"] = new ParameterText("not-an-email"),
				["--flavor"] = new ParameterText("old"),
				["--count"] = new ParameterNumber(double.NaN),
				["--extras"] = new ParameterText("false"),
				["--undeclared"] = new ParameterText("value"),
			})
			{
				FlightPlanContext context = new FlightPlanContext();
				Assert.Throws<BoardingPassParameterException>(() => parameters.Confirm(context, new Dictionary<string, BoardingPassParameterValue?> { [invalid.Key] = invalid.Value }));
				Assert.Empty(context.Snapshot());
			}
			Assert.Throws<BoardingPassParameterException>(() => parameters.Confirm(new FlightPlanContext(), new Dictionary<string, BoardingPassParameterValue?> { ["--email"] = null }));
		}

		[Fact]
		public void String_replacements_can_supply_a_default_without_changing_the_definition()
		{
			BoardingPassParameters parameters = Parse("""{"parameters":{"--email":{"type":"email","label":"Email","default":"$(oidctoken:useremail)"}}}""");
			IReadOnlyDictionary<string, BoardingPassParameterValue?> values = parameters.CreateValues(new Dictionary<string, string?> { ["oidctoken:useremail"] = "user@example.test" });
			Assert.Equal(new ParameterText("user@example.test"), values["--email"]);
			Assert.Equal(new ParameterText("$(oidctoken:useremail)"), parameters.Definitions[0].Default);
		}

		[Theory]
		[InlineData("$(a)$(b)", "firstsecond")]
		[InlineData("$(a).$(b)", "first.second")]
		[InlineData("$(a) $(b)", "first second")]
		[InlineData("$(a)$(unknown)$(b)", "first$(unknown)second")]
		[InlineData("$(a)$(unset)$(b)", "first$(unset)second")]
		public void Default_replacements_expand_each_token_and_preserve_unresolved_tokens(string template, string expected)
		{
			string json = JsonSerializer.Serialize(new { parameters = new Dictionary<string, object> { ["--value"] = new { type = "string", label = "Value", @default = template } } });
			BoardingPassParameters parameters = Parse(json);
			IReadOnlyDictionary<string, BoardingPassParameterValue?> values = parameters.CreateValues(new Dictionary<string, string?>
			{
				["a"] = "first",
				["b"] = "second",
				["unset"] = null,
			});
			Assert.Equal(new ParameterText(expected), values["--value"]);
			Assert.Equal(new ParameterText(template), parameters.Definitions[0].Default);
		}

		[Theory]
		[InlineData(null, false)]
		[InlineData("", false)]
		[InlineData("synthetic-secret", false)]
		[InlineData("first\r\nsecond", false)]
		[InlineData(null, true)]
		[InlineData("", true)]
		public void Password_definitions_are_rejected_without_echoing_defaults(string? defaultValue, bool required)
		{
			Dictionary<string, object?> definition = new Dictionary<string, object?> { ["type"] = "password", ["label"] = "Secret", ["required"] = required };
			if (defaultValue != null)
			{
				definition["default"] = defaultValue;
			}
			string json = JsonSerializer.Serialize(new { parameters = new Dictionary<string, object> { ["--set:password"] = definition } });
			BoardingPassParameterException failure = Assert.Throws<BoardingPassParameterException>(() => Parse(json));
			Assert.Equal("--set:password", failure.Argument);
			Assert.Contains("Password parameters are not supported", failure.Message);
			if (!String.IsNullOrEmpty(defaultValue))
			{
				Assert.DoesNotContain(defaultValue, failure.ToString(), StringComparison.Ordinal);
			}
		}
	}
}
