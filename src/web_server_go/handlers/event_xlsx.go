package handlers

import (
	"fmt"
	"math"
	"time"

	"github.com/xuri/excelize/v2"
)

// wallTimeForSample converts daemon-internal sample timestamp to wall clock.
// triggerMonoMs = daemon monotonic ms at trigger, triggerWallSec = Unix epoch seconds at trigger.
// sampleMs = daemon monotonic ms of the sample.
func wallTimeForSample(sampleMs, triggerMonoMs uint32, triggerWallSec uint32) time.Time {
	if triggerWallSec == 0 {
		// Fallback: treat as Unix ms (will show 1970 for old data)
		return time.UnixMilli(int64(sampleMs))
	}
	offsetMs := int64(sampleMs) - int64(triggerMonoMs)
	return time.Unix(int64(triggerWallSec), offsetMs*1e6)
}

func fmtWallTime(t time.Time) string {
	return t.Format("15:04:05.000")
}

func fmtWallDate(t time.Time) string {
	return t.Format("02.01.2006")
}

// buildEventXLSX creates an XLSX workbook with header, charts, then data table.
func buildEventXLSX(evt *eventDetailJSON, blockIdx int) (*excelize.File, error) {
	f := excelize.NewFile()
	sheet := "Incident Report"
	f.SetSheetName("Sheet1", sheet)

	// A3 Landscape page setup
	f.SetPageLayout(sheet,
		&excelize.PageLayoutOptions{
			Size:        &[]int{8}[0], // 8 = A3
			Orientation: &[]string{"landscape"}[0],
		},
	)

	// Styles
	titleStyle, _ := f.NewStyle(&excelize.Style{
		Font: &excelize.Font{Bold: true, Size: 14},
	})
	boldStyle, _ := f.NewStyle(&excelize.Style{
		Font: &excelize.Font{Bold: true},
	})
	headerStyle, _ := f.NewStyle(&excelize.Style{
		Font:      &excelize.Font{Bold: true, Color: "FFFFFF", Size: 10},
		Fill:      excelize.Fill{Type: "pattern", Pattern: 1, Color: []string{"2F5496"}},
		Alignment: &excelize.Alignment{Horizontal: "center"},
	})

	// Center-align style for header data values
	centerStyle, _ := f.NewStyle(&excelize.Style{
		Alignment: &excelize.Alignment{Horizontal: "center"},
	})

	// Wall clock time references
	triggerWall := wallTimeForSample(evt.TriggerTimeMs, evt.TriggerTimeMs, evt.TriggerWallSec)

	// Fixed interval: trigger ± pre/post seconds (from daemon config)
	preSec := evt.PreSeconds
	postSec := evt.PostSeconds
	if preSec == 0 {
		preSec = 30
	} // fallback
	if postSec == 0 {
		postSec = 20
	}
	startWall := triggerWall.Add(-time.Duration(preSec) * time.Second)
	endWall := triggerWall.Add(time.Duration(postSec) * time.Second)

	// Compute peak
	var peakG float64
	for _, s := range evt.Samples {
		mag := math.Sqrt(float64(s.AccelX*s.AccelX+s.AccelY*s.AccelY+(s.AccelZ-9.81)*(s.AccelZ-9.81))) / 9.81
		if mag > peakG {
			peakG = mag
		}
	}

	// Row 1: Title
	f.SetCellValue(sheet, "A1", "INCIDENT REPORT")
	f.SetCellStyle(sheet, "A1", "A1", titleStyle)

	// Row 3: Date, Interval (row 2 = empty spacer)
	f.SetCellValue(sheet, "A3", "Date:")
	f.SetCellValue(sheet, "B3", fmtWallDate(triggerWall))
	f.SetCellValue(sheet, "C3", "Start:")
	f.SetCellValue(sheet, "D3", fmtWallTime(startWall))
	f.SetCellValue(sheet, "E3", "End:")
	f.SetCellValue(sheet, "F3", fmtWallTime(endWall))
	f.SetCellStyle(sheet, "A3", "A3", boldStyle)
	f.SetCellStyle(sheet, "C3", "C3", boldStyle)
	f.SetCellStyle(sheet, "E3", "E3", boldStyle)
	f.SetCellStyle(sheet, "B3", "B3", centerStyle)
	f.SetCellStyle(sheet, "D3", "D3", centerStyle)
	f.SetCellStyle(sheet, "F3", "F3", centerStyle)

	// Row 5: Trigger info (row 4 = empty spacer)
	f.SetCellValue(sheet, "A5", "Trigger:")
	f.SetCellValue(sheet, "B5", evt.TriggerType)
	f.SetCellValue(sheet, "C5", "Severity:")
	f.SetCellValue(sheet, "D5", evt.Severity)
	f.SetCellValue(sheet, "E5", "Peak (g):")
	f.SetCellValue(sheet, "F5", math.Round(peakG*100)/100)
	f.SetCellStyle(sheet, "A5", "A5", boldStyle)
	f.SetCellStyle(sheet, "C5", "C5", boldStyle)
	f.SetCellStyle(sheet, "E5", "E5", boldStyle)
	f.SetCellStyle(sheet, "B5", "B5", centerStyle)
	f.SetCellStyle(sheet, "D5", "D5", centerStyle)
	f.SetCellStyle(sheet, "F5", "F5", centerStyle)

	// Row 7: Duration, samples, rate (row 6 = empty spacer)
	f.SetCellValue(sheet, "A7", "Duration (s):")
	f.SetCellValue(sheet, "B7", evt.DurationSec)
	f.SetCellValue(sheet, "C7", "Pre/Post:")
	f.SetCellValue(sheet, "D7", fmt.Sprintf("%d / %d", evt.PreSamples, evt.PostSamples))
	f.SetCellValue(sheet, "E7", "Rate (Hz):")
	f.SetCellValue(sheet, "F7", evt.SampleRateHz)
	f.SetCellStyle(sheet, "A7", "A7", boldStyle)
	f.SetCellStyle(sheet, "C7", "C7", boldStyle)
	f.SetCellStyle(sheet, "E7", "E7", boldStyle)
	f.SetCellStyle(sheet, "B7", "B7", centerStyle)
	f.SetCellStyle(sheet, "D7", "D7", centerStyle)
	f.SetCellStyle(sheet, "F7", "F7", centerStyle)

	// Column widths
	f.SetColWidth(sheet, "A", "A", 16)
	f.SetColWidth(sheet, "B", "H", 14)

	// Data table starts after charts. Charts need data first, so write data starting at a known row.
	// Layout: rows 1-7 = header (with spacers), rows 9-63 = charts area (3 charts * ~18 rows), row 66+ = data table

	dataHeaderRow := 76
	dataStartRow := 77

	// Write data table header
	headers := []string{"Time", "Speed (km/h)", "AX (g)", "AY (g)", "AZ (g)",
		"Gyro X (°/s)", "Gyro Y (°/s)", "Gyro Z (°/s)"}
	for i, h := range headers {
		c := cell(i+1, dataHeaderRow)
		f.SetCellValue(sheet, c, h)
		f.SetCellStyle(sheet, c, c, headerStyle)
	}

	// Downsample
	step := 1
	if len(evt.Samples) > 1000 {
		step = len(evt.Samples) / 1000
	}

	// Track min/max for Y-axis scaling
	axMin, axMax := math.MaxFloat64, -math.MaxFloat64
	ayMin, ayMax := math.MaxFloat64, -math.MaxFloat64
	spdMin, spdMax := math.MaxFloat64, -math.MaxFloat64

	row := dataStartRow
	for i := 0; i < len(evt.Samples); i += step {
		s := evt.Samples[i]
		speedKmh := float64(s.SpeedMph) * 1.60934
		axG := float64(s.AccelX) / 9.81
		ayG := float64(s.AccelY) / 9.81
		azG := float64(s.AccelZ-9.81) / 9.81

		if axG < axMin {
			axMin = axG
		}
		if axG > axMax {
			axMax = axG
		}
		if ayG < ayMin {
			ayMin = ayG
		}
		if ayG > ayMax {
			ayMax = ayG
		}
		if speedKmh < spdMin {
			spdMin = speedKmh
		}
		if speedKmh > spdMax {
			spdMax = speedKmh
		}

		sWall := wallTimeForSample(s.TimestampMs, evt.TriggerTimeMs, evt.TriggerWallSec)
		f.SetCellValue(sheet, cell(1, row), fmtWallTime(sWall))
		f.SetCellValue(sheet, cell(2, row), math.Round(speedKmh*10)/10)
		f.SetCellValue(sheet, cell(3, row), math.Round(axG*1000)/1000)
		f.SetCellValue(sheet, cell(4, row), math.Round(ayG*1000)/1000)
		f.SetCellValue(sheet, cell(5, row), math.Round(azG*1000)/1000)
		f.SetCellValue(sheet, cell(6, row), math.Round(float64(s.GyroX)*100)/100)
		f.SetCellValue(sheet, cell(7, row), math.Round(float64(s.GyroY)*100)/100)
		f.SetCellValue(sheet, cell(8, row), math.Round(float64(s.GyroZ)*100)/100)
		row++
	}
	lastRow := row - 1

	// Compute tight Y-axis bounds with small padding
	yBounds := func(mn, mx float64) (*float64, *float64) {
		pad := (mx - mn) * 0.05
		if pad < 0.1 {
			pad = 0.1
		}
		lo := math.Floor((mn-pad)*10) / 10
		hi := math.Ceil((mx+pad)*10) / 10
		return &lo, &hi
	}
	axYMin, axYMax := yBounds(axMin, axMax)
	ayYMin, ayYMax := yBounds(ayMin, ayMax)
	spdYMin, spdYMax := yBounds(math.Max(0, spdMin), spdMax)

	// Charts
	dataRange := func(col int) string {
		colName, _ := excelize.ColumnNumberToName(col)
		return fmt.Sprintf("'%s'!$%s$%d:$%s$%d", sheet, colName, dataStartRow, colName, lastRow)
	}
	catRange := dataRange(1)

	chartTitle := func(name string) string {
		return fmt.Sprintf("%s  —  %s  %s – %s",
			name, fmtWallDate(triggerWall),
			fmtWallTime(startWall), fmtWallTime(endWall))
	}

	// Chart 1: AX (row 9)
	axChart := &excelize.Chart{
		Type:  excelize.Line,
		Title: excelize.ChartTitle{Paragraph: []excelize.RichTextRun{{Text: chartTitle("Longitudinal Acceleration AX (g)")}}},
		XAxis: excelize.ChartAxis{Title: excelize.ChartTitle{Paragraph: []excelize.RichTextRun{{Text: "Time"}}}},
		YAxis: excelize.ChartAxis{Title: excelize.ChartTitle{Paragraph: []excelize.RichTextRun{{Text: "g"}}}, Minimum: axYMin, Maximum: axYMax},
		Series: []excelize.ChartSeries{
			{Name: "AX", Categories: catRange, Values: dataRange(3)},
		},
		Dimension: excelize.ChartDimension{Width: 1500, Height: 420},
		PlotArea:  excelize.ChartPlotArea{ShowVal: false},
	}
	f.AddChart(sheet, "A9", axChart)

	// Chart 2: AY (row 31)
	ayChart := &excelize.Chart{
		Type:  excelize.Line,
		Title: excelize.ChartTitle{Paragraph: []excelize.RichTextRun{{Text: chartTitle("Lateral Acceleration AY (g)")}}},
		XAxis: excelize.ChartAxis{Title: excelize.ChartTitle{Paragraph: []excelize.RichTextRun{{Text: "Time"}}}},
		YAxis: excelize.ChartAxis{Title: excelize.ChartTitle{Paragraph: []excelize.RichTextRun{{Text: "g"}}}, Minimum: ayYMin, Maximum: ayYMax},
		Series: []excelize.ChartSeries{
			{Name: "AY", Categories: catRange, Values: dataRange(4)},
		},
		Dimension: excelize.ChartDimension{Width: 1500, Height: 420},
		PlotArea:  excelize.ChartPlotArea{ShowVal: false},
	}
	f.AddChart(sheet, "A31", ayChart)

	// Chart 3: Speed (row 53)
	speedChart := &excelize.Chart{
		Type:  excelize.Line,
		Title: excelize.ChartTitle{Paragraph: []excelize.RichTextRun{{Text: chartTitle("Speed (km/h)")}}},
		XAxis: excelize.ChartAxis{Title: excelize.ChartTitle{Paragraph: []excelize.RichTextRun{{Text: "Time"}}}},
		YAxis: excelize.ChartAxis{Title: excelize.ChartTitle{Paragraph: []excelize.RichTextRun{{Text: "km/h"}}}, Minimum: spdYMin, Maximum: spdYMax},
		Series: []excelize.ChartSeries{
			{Name: "Speed", Categories: catRange, Values: dataRange(2)},
		},
		Dimension: excelize.ChartDimension{Width: 1500, Height: 420},
		PlotArea:  excelize.ChartPlotArea{ShowVal: false},
	}
	f.AddChart(sheet, "A53", speedChart)

	return f, nil
}

func cell(col, row int) string {
	name, _ := excelize.CoordinatesToCellName(col, row)
	return name
}
