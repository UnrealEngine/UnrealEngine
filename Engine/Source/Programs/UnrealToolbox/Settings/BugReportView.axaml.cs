// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Interactivity;

namespace UnrealToolbox
{
	partial class BugReportView : UserControl
	{
		string _previousText = String.Empty;
		int _automaticLineBreak = -1;

		public BugReportView()
		{
			InitializeComponent();
			_descriptionBox.AddHandler(KeyDownEvent, OnDescriptionKeyDown, RoutingStrategies.Tunnel);
		}

		public BugReportView(BugReportViewModel viewModel) : this()
		{
			DataContext = viewModel;
		}

		void OnDescriptionKeyDown(object? sender, KeyEventArgs e)
		{
			if (e.Key == Key.Back && (e.KeyModifiers & ~KeyModifiers.Shift) == KeyModifiers.None
				&& _automaticLineBreak >= 0 && !_descriptionBox.IsReadOnly
				&& _descriptionBox.SelectionStart == _descriptionBox.SelectionEnd
				&& _descriptionBox.CaretIndex == _automaticLineBreak + 1 && _descriptionBox.Text == _previousText)
			{
				// Let the control delete text across an automatic wrap.
				_descriptionBox.CaretIndex = _automaticLineBreak;
			}
		}

		void OnDescriptionTextChanged(object? sender, TextChangedEventArgs e)
		{
			string text = _descriptionBox.Text ?? String.Empty;
			if (text == _previousText)
			{
				return;
			}

			int caret = _descriptionBox.CaretIndex;
			int selectionStart = _descriptionBox.SelectionStart;
			int selectionEnd = _descriptionBox.SelectionEnd;
			int automaticLineBreak = _automaticLineBreak;
			// Reflow only the line break inserted by this view.
			if (automaticLineBreak >= 0 && !text.AsSpan().StartsWith(_previousText.AsSpan(0, automaticLineBreak + 1), StringComparison.Ordinal))
			{
				automaticLineBreak = text.AsSpan().EndsWith(_previousText.AsSpan(automaticLineBreak), StringComparison.Ordinal)
					? automaticLineBreak + text.Length - _previousText.Length
					: -1;
			}
			if (automaticLineBreak >= 0)
			{
				text = text.Remove(automaticLineBreak, 1);
				caret = caret > automaticLineBreak ? caret - 1 : caret;
				selectionStart = selectionStart > automaticLineBreak ? selectionStart - 1 : selectionStart;
				selectionEnd = selectionEnd > automaticLineBreak ? selectionEnd - 1 : selectionEnd;
			}

			string wrapped = BugReportRequest.WrapFirstLine(text);
			_automaticLineBreak = wrapped == text ? -1 : wrapped.IndexOf('\n', StringComparison.Ordinal);
			_previousText = wrapped;
			if (wrapped == _descriptionBox.Text)
			{
				return;
			}
			if (_automaticLineBreak >= 0)
			{
				caret = caret >= _automaticLineBreak ? caret + 1 : caret;
				selectionStart = selectionStart >= _automaticLineBreak ? selectionStart + 1 : selectionStart;
				selectionEnd = selectionEnd >= _automaticLineBreak ? selectionEnd + 1 : selectionEnd;
			}
			_descriptionBox.SetCurrentValue(TextBox.TextProperty, wrapped);
			_descriptionBox.CaretIndex = caret;
			_descriptionBox.SelectionStart = selectionStart;
			_descriptionBox.SelectionEnd = selectionEnd;
		}
	}
}
