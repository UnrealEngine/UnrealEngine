import { mergeStyles, mergeStyleSets, Text, ComboBox, IComboBoxOption, SelectableOptionMenuItemType } from "@fluentui/react";
import { TestPhaseStatus, TestSessionResult } from "./testData";
import dashboard, { StatusColor } from "horde/backend/Dashboard";
import { useEffect, useState } from "react";
import { TestPhaseOutcome } from "./api";

export const MultiOptionChooser: React.FC<{options: IComboBoxOption[], initialSelection: string[], updateKeys: (selectedKeys: string[]) => void, placeholder?: string, style?: any, disabled?: boolean }> = ({ options, initialSelection, updateKeys, placeholder, style, disabled }) => {
    const [selection, setSelection] = useState<string[]>(initialSelection);
    const optionsWithSelectAll = [...options];

    useEffect(() => {
        // keep input selection in sync
        if (selection.toString() !== initialSelection.toString()) {
            setSelection(initialSelection);
        }
    }, [initialSelection]);

    if (selection.length === options.length) {
        selection.push('selectAll');
    }

    optionsWithSelectAll.unshift({ key: 'selectAll', text: 'Select All', itemType: SelectableOptionMenuItemType.SelectAll });

    return <ComboBox styles={{ root: style }} placeholder={placeholder ?? "None"} selectedKey={selection} multiSelect options={optionsWithSelectAll} disabled={disabled}
        onChange={(_, option) => {
            if (option) {
                if (option.itemType === SelectableOptionMenuItemType.SelectAll) {
                    setSelection(option.selected? optionsWithSelectAll.map((o) => o.key as string) : []);
                    return;
                }
                const key = option.key as string;
                const index = selection.indexOf(key);
                if (index === -1 && option.selected) {
                    selection.push(key);
                } else if (index >= 0 && !option.selected) {
                    selection.splice(index, 1);
                }
                setSelection([...selection]);
            }
        }}
        onMenuDismissed={() => {
            updateKeys(selection.filter((k) => k !== 'selectAll'));
        }} />
};

const styles = mergeStyleSets({

    stripes: {
        backgroundImage: 'repeating-linear-gradient(-45deg, rgba(255, 255, 255, .2) 25%, transparent 25%, transparent 50%, rgba(255, 255, 255, .2) 50%, rgba(255, 255, 255, .2) 75%, transparent 75%, transparent)',
    }

});

export type StatusBarStack = {
    value: number,
    title?: string,
    titleValue?: string,
    color?: string,
    onClick?: () => void,
    stripes?: boolean,
}

export const StatusBar = (stack: StatusBarStack[], width: number, height: number, basecolor?: string, style?: any): JSX.Element => {

    stack = stack.filter(s => s.value > 0);

    const mainTitle = stack.map((item) => {
        return !item.titleValue ? `${Math.ceil(item.value)}% ${item.title}` : `${item.titleValue} ${item.title}`
    }).join(' ');

    return (
        <div className={mergeStyles({ backgroundColor: basecolor, width: width, height: height, verticalAlign: 'middle', display: "flex" }, style)} title={mainTitle}>
            {stack.map((item) => <span key={item.title!}
                onClick={item.onClick}
                className={item.stripes ? styles.stripes : undefined}
                style={{
                width: `${item.value}%`, height: '100%',
                backgroundColor: item.color,
                display: 'block',
                cursor: item.onClick ? 'pointer' : 'inherit',
                backgroundSize: `${height * 2}px ${height * 2}px`
                }} />)}
        </div>
    );
}

export const SessionStatusBar = (session: TestSessionResult, width: number, height: number): JSX.Element | undefined => {
    const sessionTotalCount = session.phaseSucceededCount + session.phaseFailedCount + session.phaseUnspecifiedCount;
    const metaFailedFactor = Math.ceil(session.phaseFailedCount / (sessionTotalCount || 1) * 50) / 50;
    const metaUnspecifiedFactor = Math.ceil(session.phaseUnspecifiedCount / (sessionTotalCount || 1) * 50) / 50;

    const bDisplayBar = (metaFailedFactor + metaUnspecifiedFactor) > 0 && metaFailedFactor < 1 && metaUnspecifiedFactor < 1;
    if (!bDisplayBar) return undefined

    const statusColors = dashboard.getStatusColors();

    const stack: StatusBarStack[] = [
        {
            value: metaUnspecifiedFactor * 100,
            title: "Unspecified",
            titleValue: `${ Math.ceil(session.phaseUnspecifiedCount / (sessionTotalCount || 1) * 100)}%`,
            color: statusColors.get(StatusColor.Unspecified)!,
            stripes: true
        },
        {
            value: metaFailedFactor * 100,
            title: "Failure",
            titleValue: `${ Math.ceil(session.phaseFailedCount / (sessionTotalCount || 1) * 100)}%`,
            color: statusColors.get(StatusColor.Failure)!,
            stripes: true
        }
    ];

    return StatusBar(stack, width, height, statusColors.get(StatusColor.Success)!, { margin: '3px !important' });
}

export const StatusPie = (stack: StatusBarStack[], radius: number, style?: any): JSX.Element => {

    const width = radius * 2;
    const height = width;

    stack = stack.filter(s => s.value > 0);
    let offset = 0;
    const stackOffsets = stack.map(s => {
        const stepOffset = offset;
        offset += s.value;
        return stepOffset;
    });

    const mainTitle = stack.map((item) => {
        return item.titleValue === undefined ? `${Math.ceil(item.value)}% ${item.title}` : `${item.titleValue} ${item.title}`
    }).join(' ');

    return (
        <div className={mergeStyles({ width: width, height: height, verticalAlign: 'middle', display: "flex" }, style)} title={mainTitle}>
            <svg width={width} height={height} viewBox={`0 0 64 64`}>
                {stack.map((item, index) => <circle key={item.title!} r="25%" cx="50%" cy="50%" strokeWidth="50%" transform={`rotate(-90) translate(-64)`} fill="transparent"
                                        stroke={item.color}
                                        strokeDashoffset={`-${stackOffsets[index]}`}
                                        strokeDasharray={`${item.value} 100`}
                                        onClick={item.onClick} />)
                }
            </svg>
        </div>
    );
}

export const SessionStatusPie = (session: TestSessionResult, radius: number): JSX.Element | undefined => {
    const sessionTotalCount = session.phaseSucceededCount + session.phaseFailedCount + session.phaseUnspecifiedCount;
    const metaFailedFactor = Math.ceil(session.phaseFailedCount / (sessionTotalCount || 1) * 100) / 100;
    const metaUnspecifiedFactor = Math.ceil(session.phaseUnspecifiedCount / (sessionTotalCount || 1) * 100) / 100;

    const bDisplayBar = (metaFailedFactor + metaUnspecifiedFactor) > 0 && (metaFailedFactor + metaUnspecifiedFactor) < 1;
    if (!bDisplayBar) return;

    const statusColors = dashboard.getStatusColors();

    const stack: StatusBarStack[] = [
        {
            value: metaUnspecifiedFactor * 100,
            title: "Unspecified",
            color: statusColors.get(StatusColor.Unspecified)!
        },
        {
            value: metaFailedFactor * 100,
            title: "Failure",
            color: statusColors.get(StatusColor.Failure)!
        },
        {
            value: (1 - (metaFailedFactor + metaUnspecifiedFactor)) * 100,
            title: "Passed",
            color: statusColors.get(StatusColor.Success)!
        }
    ];

    return StatusPie(stack, radius);
}

export const PhasesStatusPie = (phases: TestPhaseStatus[], radius: number): JSX.Element | undefined => {
    let totalCount = phases.length || 1;
    let phaseFailedCount = 0;
    let phaseUnspecifiedCount = 0;
    phases.forEach(p => {
        switch (p.outcome) {
            case TestPhaseOutcome.Skipped:
                --totalCount;
                break;
            case TestPhaseOutcome.Failed:
            case TestPhaseOutcome.Interrupted:
                ++phaseFailedCount;
                break;
            case TestPhaseOutcome.Unknown:
            case TestPhaseOutcome.NotRun:
                ++phaseUnspecifiedCount;
                break;
        }
    });

    const failedFactor = Math.ceil(phaseFailedCount / totalCount * 100) / 100;
    const unspecifiedFactor = Math.ceil(phaseUnspecifiedCount / totalCount * 100) / 100;

    const statusColors = dashboard.getStatusColors();

    const stack: StatusBarStack[] = [
        {
            value: unspecifiedFactor * 100,
            title: "Unspecified",
            color: statusColors.get(StatusColor.Unspecified)!
        },
        {
            value: failedFactor * 100,
            title: "Failure",
            color: statusColors.get(StatusColor.Failure)!
        },
        {
            value: (1 - (failedFactor + unspecifiedFactor)) * 100,
            title: "Passed",
            color: statusColors.get(StatusColor.Success)!
        }
    ];

    return StatusPie(stack, radius);
}

export const SessionValues = (session: TestSessionResult, style?: any): JSX.Element => {
    const statusColors = dashboard.getStatusColors();
    return <Text style={style}>
                {!!session.phaseUnspecifiedCount && <span style={{color: statusColors.get(StatusColor.Unspecified)}}> Unspecified: {session.phaseUnspecifiedCount}</span>}
                {!!session.phaseFailedCount && <span style={{color: statusColors.get(StatusColor.Failure)}}> Failed: {session.phaseFailedCount}</span>}
                {!!session.phaseSucceededCount && <span style={{color: statusColors.get(StatusColor.Success)}}> Success: {session.phaseSucceededCount}</span>}
            </Text>
}
