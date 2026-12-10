// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Globalization;
using CommunityToolkit.Mvvm.ComponentModel;

namespace UnrealToolbox.Plugins.UnrealOnboard
{
	sealed class BoardingPassParameterChoice
	{
		public BoardingPassParameterValue? Value { get; }
		public string Label { get; }
		public bool IsEnabled { get; }
		public bool IsDivider { get; }

		public BoardingPassParameterChoice(BoardingPassParameterValue? value, string label, bool isEnabled = true, bool isDivider = false)
		{
			Value = value;
			Label = label;
			IsEnabled = isEnabled;
			IsDivider = isDivider;
		}
	}

	sealed class BoardingPassParameterViewModel : ObservableObject
	{
		string _text;
		bool _isChecked;
		BoardingPassParameterChoice? _selectedChoice;
		BoardingPassParameterValue? _comboValue;

		public BoardingPassParameter Definition { get; }
		public IReadOnlyList<BoardingPassParameterChoice> Choices { get; }
		public string Caption => Definition.Required ? Definition.Label + " *" : Definition.Label;
		public bool HasDescription => !string.IsNullOrEmpty(Definition.Description);
		public bool IsCheckbox => Definition.Type == BoardingPassParameterType.Checkbox;
		public bool IsComboBox => Definition.Type == BoardingPassParameterType.ComboBox;
		public bool HasTextInput => !IsCheckbox && (!IsComboBox || Definition.FreeInput);
		public char PasswordCharacter => Definition.IsSecret ? '\u25CF' : '\0';
		public string? Error => Definition.Validate(Value);
		public bool HasError => Error != null;
		public bool IsValid => Error == null;

		public string Text
		{
			get => _text;
			set
			{
				if (SetProperty(ref _text, value ?? ""))
				{
					if (IsComboBox)
					{
						_comboValue = Text.Length == 0 ? null : new ParameterText(Text);
						_selectedChoice = null;
						OnPropertyChanged(nameof(SelectedChoice));
					}
					OnValueChanged();
				}
			}
		}

		public bool IsChecked
		{
			get => _isChecked;
			set
			{
				if (SetProperty(ref _isChecked, value))
				{
					OnValueChanged();
				}
			}
		}

		public BoardingPassParameterChoice? SelectedChoice
		{
			get => _selectedChoice;
			set
			{
				if (value is { IsEnabled: false })
				{
					return;
				}
				if (SetProperty(ref _selectedChoice, value))
				{
					_comboValue = value?.Value;
					if (Definition.FreeInput)
					{
						SetProperty(ref _text, Format(value?.Value), nameof(Text));
					}
					OnValueChanged();
				}
			}
		}

		public BoardingPassParameterValue? Value
		{
			get
			{
				if (IsCheckbox)
				{
					return new ParameterBoolean(IsChecked);
				}
				if (IsComboBox)
				{
					return _comboValue;
				}
				if (Definition.Type == BoardingPassParameterType.Number)
				{
					if (string.IsNullOrWhiteSpace(Text))
					{
						return null;
					}
					if (double.TryParse(Text, NumberStyles.Float, CultureInfo.CurrentCulture, out double number))
					{
						return new ParameterNumber(number);
					}
				}
				return new ParameterText(Text);
			}
		}

		public BoardingPassParameterViewModel(BoardingPassParameter definition, BoardingPassParameterValue? value)
		{
			Definition = definition;
			_text = Format(value);
			_isChecked = value is ParameterBoolean { Value: true };
			_comboValue = value;
			List<BoardingPassParameterChoice> choices = new List<BoardingPassParameterChoice>();
			if (IsComboBox && !definition.Required)
			{
				choices.Add(new BoardingPassParameterChoice(null, "No selection"));
			}
			choices.AddRange(definition.Options.Select(option => new BoardingPassParameterChoice(
				option.Value, option.Label ?? "", !option.Disabled && !option.IsDivider, option.IsDivider)));
			Choices = choices.AsReadOnly();
			_selectedChoice = choices.FirstOrDefault(choice => choice.IsEnabled && choice.Value == value);
		}

		public void ClearSecret()
		{
			if (Definition.IsSecret)
			{
				Text = "";
			}
		}

		void OnValueChanged()
		{
			OnPropertyChanged(nameof(Value));
			OnPropertyChanged(nameof(Error));
			OnPropertyChanged(nameof(HasError));
			OnPropertyChanged(nameof(IsValid));
		}

		static string Format(BoardingPassParameterValue? value) => value switch
		{
			ParameterText text => text.Value,
			ParameterNumber number => number.Value.ToString("R", CultureInfo.CurrentCulture),
			_ => "",
		};
	}
}
