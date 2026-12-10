// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using Google.Apis.Sheets.v4;
using Google.Apis.Sheets.v4.Data;


namespace SheetsHelper;

public class SheetWrapper
{
	public SheetsService Service { get; protected set; }

	public string SpreadsheetID { get; protected set; }

	public Sheet SourceSheet { get; protected set; }

	public SheetProperties Properties
	{
		get { return SourceSheet.Properties; }
	}

	public int ColumnCount
	{
		get { return Properties.GridProperties.ColumnCount.Value; }
	}

	public int RowCount
	{
		get { return Properties.GridProperties.RowCount.Value; }
	}

	public int SheetID
	{
		get { return SourceSheet.Properties.SheetId.Value; }
	}

	public string Title
	{
		get { return SourceSheet.Properties.Title; }
	}

	public SheetWrapper(SheetsService InService, string InSpreadsheetID, Sheet InSheet)
	{
		Service = InService;
		SpreadsheetID = InSpreadsheetID;
		SourceSheet = InSheet;
	}

	public void Refresh()
	{
		SheetsUtils.TryCheckQuotaSync();
		Spreadsheet Response = Service.Spreadsheets.Get(SpreadsheetID).Execute();
		Sheet RefreshedSheet = Response.Sheets.FirstOrDefault(S => S.Properties.SheetId == SheetID);
		if (RefreshedSheet == null)
		{
			// Leave SourceSheet alone, so the failure is reported here rather than as a null dereference
			// from whichever property the caller happens to read next.
			throw new InvalidOperationException($"Sheet '{Title}' (id {SheetID}) is no longer present in spreadsheet {SpreadsheetID}.");
		}
		SourceSheet = RefreshedSheet;
	}

	// Returns a 2D container of the values of cells within the given range. The elements of the outer container are determined by the MajorDimension. For example: this returns a list of lists of cells in each row by default.
	public IList<IList<object>> GetCellValues(string A1Range, SpreadsheetsResource.ValuesResource.GetRequest.MajorDimensionEnum MajorDimension = SpreadsheetsResource.ValuesResource.GetRequest.MajorDimensionEnum.ROWS)
	{
		string Range = A1Range;
		if(!Range.Contains("!"))
		{
			Range = string.Format("'{0}'!{1}", Title, Range);
		}
		SpreadsheetsResource.ValuesResource.GetRequest Request = Service.Spreadsheets.Values.Get(SpreadsheetID, Range);
		Request.MajorDimension = MajorDimension;
		SheetsUtils.TryCheckQuotaSync();
		ValueRange Values = Request.Execute();
		return Values.Values != null ? Values.Values : new List<IList<object>>();
	}

	public void InsertRows(int RowIndex, int RowCount)
	{
		/*
		 * https://developers.google.com/sheets/samples/rowcolumn
		 */

		// define the range
		DimensionRange Range = new DimensionRange();
		Range.SheetId = SheetID;
		Range.StartIndex = RowIndex;
		Range.EndIndex = RowIndex + RowCount;
		Range.Dimension = "ROWS";

		// create a request to insert the dimension
		Request Request = new Request();
		Request.InsertDimension = new InsertDimensionRequest();
		Request.InsertDimension.Range = Range;
		Request.InsertDimension.InheritFromBefore = false;

		// Request to update the spreadsheet
		BatchUpdateSpreadsheetRequest BatchRequest = new BatchUpdateSpreadsheetRequest();
		BatchRequest.Requests = new List<Request> { Request };

		SheetsUtils.TryCheckQuotaSync();
		Service.Spreadsheets.BatchUpdate(BatchRequest, SpreadsheetID).Execute(); // Replace Spreadsheet.SpreadsheetId with your recently created spreadsheet ID

		Properties.GridProperties.RowCount += RowCount;
	}

	public void AppendColumns(int ColumnCount)
	{
		/*
		 * https://developers.google.com/sheets/samples/rowcolumn
		 */

		// create a request to insert the dimension
		Request Request = new Request();
		Request.AppendDimension = new AppendDimensionRequest();
		Request.AppendDimension.Length = ColumnCount;
		Request.AppendDimension.Dimension = "COLUMNS";

		// Request to update the spreadsheet
		BatchUpdateSpreadsheetRequest BatchRequest = new BatchUpdateSpreadsheetRequest();
		BatchRequest.Requests = new List<Request> { Request };

		SheetsUtils.TryCheckQuotaSync();
		Service.Spreadsheets.BatchUpdate(BatchRequest, SpreadsheetID).Execute();

		Properties.GridProperties.ColumnCount += ColumnCount;
	}

	public void AppendRows(int RowCount)
	{
		/*
		 * https://developers.google.com/sheets/samples/rowcolumn
		 */

		// create a request to insert the dimension
		Request Request = new Request();
		Request.AppendDimension = new AppendDimensionRequest();
		Request.AppendDimension.Length = RowCount;
		Request.AppendDimension.Dimension = "ROWS";

		// Request to update the spreadsheet
		BatchUpdateSpreadsheetRequest BatchRequest = new BatchUpdateSpreadsheetRequest();
		BatchRequest.Requests = new List<Request> { Request };

		SheetsUtils.TryCheckQuotaSync();
		Service.Spreadsheets.BatchUpdate(BatchRequest, SpreadsheetID).Execute();

		Properties.GridProperties.RowCount += RowCount;
	}

	public void SetRow(object[] Fields, string StartingCell = "A1")
	{
		String RefRange = string.Format("\'{0}\'!{1}", this.Title, StartingCell);

		ValueRange EntryRange = new ValueRange();
		EntryRange.MajorDimension = "ROWS";
		EntryRange.Values = new List<IList<object>> { Fields };
		EntryRange.Range = RefRange;

		BatchUpdateValuesRequest batchRequest = new BatchUpdateValuesRequest();
		batchRequest.ValueInputOption = "RAW";
		batchRequest.Data = new List<ValueRange> { EntryRange };

		SheetsUtils.TryCheckQuotaSync();
		Service.Spreadsheets.Values.BatchUpdate(batchRequest, SpreadsheetID).Execute();
	}

	public void SetRow(List<IList<object>> Fields)
	{
		ValueRange EntryRange = new ValueRange();
		EntryRange.MajorDimension = "ROWS";
		EntryRange.Values = Fields;
		// Qualified with the sheet title: an unqualified range targets the spreadsheet's first visible sheet.
		EntryRange.Range = $"'{Title}'!A1";

		BatchUpdateValuesRequest batchRequest = new BatchUpdateValuesRequest();
		batchRequest.ValueInputOption = "RAW";
		batchRequest.Data = new List<ValueRange> { EntryRange };

		SheetsUtils.TryCheckQuotaSync();
		Service.Spreadsheets.Values.BatchUpdate(batchRequest, SpreadsheetID).Execute();
	}

}
