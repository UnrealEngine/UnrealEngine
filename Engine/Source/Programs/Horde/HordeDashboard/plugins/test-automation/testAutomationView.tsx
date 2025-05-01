import { Stack, FontIcon, IComboBox, IComboBoxOption, ComboBox, IContextualMenuItem, IContextualMenuProps, Text, Spinner, SpinnerSize, Label, DefaultButton, SelectableOptionMenuItemType, TagItemSuggestion, ITag, TagPicker } from "@fluentui/react";
import { Breadcrumbs } from "horde/components/Breadcrumbs";
import { TopNav } from "horde/components/TopNav";
import { getHordeStyling } from "horde/styles/Styles";
import { observer } from "mobx-react-lite";
import { useSearchParams } from "react-router-dom";
import React, { useEffect, useState, useRef } from "react";
import { projectStore } from 'horde/backend/ProjectStore';
import { TestDataHandler, TestDataVersionRegistrar } from "./testData";
import { TestSummary } from "./testAutomationSummary";

import { TestDataV2 } from "./testDataV2Fetcher";

const handler = new TestDataHandler();

// register TestDataV2 fetcher
TestDataVersionRegistrar.register(new TestDataV2);

const MultiOptionChooser: React.FC<{options: IComboBoxOption[], initialSelection: string[], updateKeys: (selectedKeys: string[]) => void }> = ({ options, initialSelection, updateKeys }) => {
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

    return <ComboBox styles={{ root: { height: 30 } }} placeholder="None" selectedKey={selection} multiSelect options={optionsWithSelectAll}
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

const StreamChooser: React.FC = observer(() => {

    handler.subscribeToFilter();

    const stream = handler.filterState.stream;

    const options: IContextualMenuItem[] = [];
    handler.availableStreams.forEach(a => {
        options.push({
            key: `streams_${a}`,
            text: projectStore.streamById(a)?.fullname ?? a,
            onClick: () => handler.selectStream(a)
        });
    });

    const menuProps: IContextualMenuProps = {
        shouldFocusOnMount: true,
        subMenuHoverDelay: 0,
        items: options,
    };

    return <Stack style={{ paddingTop: 12, paddingBottom: 4 }} horizontal>
            <Label style={{ paddingTop: 5, paddingRight: 5 }}>Stream</Label>
            <DefaultButton style={{ width: 270, textAlign: "left" }} menuProps={menuProps} text={stream ? projectStore.streamById(stream)?.fullname : "Select"} />
        </Stack>   
    });

const onRenderSuggestionItem = (props: ITag) => {
    return <TagItemSuggestion style={{height: 'auto', whiteSpace: 'normal', maxWidth: 500}}>{props.name}</TagItemSuggestion>
}

const getTextFromTag = (item: ITag) => item.name;

const TestChooser: React.FC = observer(() => {
    
    handler.subscribeToFilter();

    const ctests: Set<string> = new Set<string>(handler.filterState.tests ?? []);
    const streamTests = handler.allStreamTestNames;

    const [testsSelection, setTestsSelection] = useState<Set<string>>(ctests);

    useEffect(() => {
        // keep input selection in sync
        if (testsSelection.size !== ctests.size || testsSelection.keys().some(s => !ctests.has(s))) {
            setTestsSelection(ctests);
        }
    }, [handler.searchUpdated]);

    if (!streamTests.length) {
            return null;
    }

    const testTags: ITag[] = streamTests.map(t => ({key: `#${t.toLowerCase()}`, name: `#${t}`}))

    const filterSelectedTests = (filterText: string, tagList: ITag[]): ITag[] => {
        if (!filterText) return [];
        const lowerText = filterText.toLowerCase();
        const closestTags = testTags.filter((tag) => tag.key.toString().indexOf(lowerText) >= 0);
        const isTagExist = closestTags.find((tag) => tag.key === lowerText);
        if (!isTagExist) closestTags.splice(0, 0, {key: lowerText, name: filterText});
        return closestTags;
    }
    const selectedItems: ITag[] = testsSelection.keys().toArray().map((key) => ({key: key.toLowerCase(), name: key} as ITag));

    return <Stack style={{ paddingTop: 12, paddingBottom: 4 }} horizontal>
            <Label style={{ paddingTop: 5, paddingRight: 5 }}>Tests</Label>
            <Stack tokens={{ childrenGap: 6 }} style={{ paddingLeft: 12 }} grow>
                <TagPicker
                        onRenderSuggestionsItem={onRenderSuggestionItem}
                        removeButtonAriaLabel="Remove"
                        selectionAriaLabel="Selected tests"
                        selectedItems={selectedItems}
                        onResolveSuggestions={filterSelectedTests}
                        getTextFromItem={getTextFromTag}
                        onChange={(tags) => {
                            if (!!tags) {
                                const keys = tags!.map(getTextFromTag);
                                keys.forEach((key) => handler.addTest(key));
                                testsSelection.difference(new Set(keys)).values().forEach(key => handler.removeTest(key));
                            } else {
                                testsSelection.values().forEach(key => handler.removeTest(key));
                            }
                            setTestsSelection(new Set(handler.filterState.tests ?? []));
                        }}
                />
                
            </Stack>
        </Stack>
});

const MetaKeyChooser: React.FC<{ onUpdateKey: (key: string) => void }> = observer(({ onUpdateKey }) => {

    handler.subscribeToFilter();

   const cmetakeys: Set<string> = new Set(handler.filterState.metadata?.keys() ?? []);
   const streamMetadataKeys = handler.allStreamMetadataKeys;

   if (!streamMetadataKeys.length) {
        return null;
   }

   const options: IContextualMenuItem[] = [];
   streamMetadataKeys.forEach(a => {
        if (cmetakeys.has(a)) {
            return;
        }
        options.push({
            key: `metakey_${a}`, text: a, onClick: () => {
                onUpdateKey(a);
            }
        });
   });

   const menuProps: IContextualMenuProps = {
        shouldFocusOnMount: true,
        subMenuHoverDelay: 0,
        items: options,
   };

   return <Stack style={{ paddingTop: 12, paddingBottom: 4 }} horizontal>
            <Label style={{ paddingTop: 5, paddingRight: 5, whiteSpace: 'nowrap' }}>Filter by</Label>
            <DefaultButton style={{width: 270, textAlign: "left" }} menuProps={menuProps} text="Metadata" />
        </Stack>   
});

const MetaValueChooser: React.FC<{ metakey: string, onRemove: (key: string) => void }> = observer(({ metakey, onRemove }) => {

    handler.subscribeToFilter();

   const cmetavalues: Set<string> = new Set(handler.filterState.metadata?.get(metakey) ?? []);
   const metavalues = handler.getAllStreamMetadataValues(metakey);

   if (!metavalues.length) {
        return null;
   }

   const options: IComboBoxOption[] = metavalues.map(t => { return { key: t, text: t } });

   return <Stack style={{ paddingTop: 12, paddingBottom: 4, }} horizontal>
            <Label style={{ paddingTop: 5, paddingRight: 5 }}>{metakey}</Label>
            <Stack style={{ padding: 1, width: 270 }}>
                <MultiOptionChooser options={options} initialSelection={cmetavalues.keys().toArray()}
                updateKeys={(keys) => {
                    metavalues.forEach(t => {
                    const selected = keys.includes(t);
                    if (!selected && cmetavalues.has(t)) {
                        handler.removeMetadata(metakey, t);
                    }
                    else if (selected && !cmetavalues.has(t)) {
                        handler.addMetadata(metakey, t);
                    }
                    });
                }} />
        </Stack>
        <DefaultButton style={{ minWidth: 0, fontSize: 11, padding: 5 }} title="remove filter"
                onClick={() => {
                    if (handler.filterState?.metadata?.keys().some((key) => key === metakey)) {
                        handler.removeMetadata(metakey);
                    }
                    onRemove(metakey);
                }}>
            <FontIcon iconName="CalculatorMultiply" />
        </DefaultButton>
    </Stack>
});


const TestAutomationSidebarLeft: React.FC = observer(() => {

    handler.subscribeToFilter();
    const filterMetaKeys = handler.filterState.metadata?.keys().toArray().sort((a, b) => a.localeCompare(b)) ?? [];

    const [metaKeys, setMetaKeys] = useState<string[]>(filterMetaKeys);
    const { hordeClasses } = getHordeStyling();

    const updateMetaKey = (key: string) => {
        const idx = metaKeys.indexOf(key);
        if (idx < 0) {
            metaKeys.push(key);
        } else {
            metaKeys.splice(idx, 1);
        }
        setMetaKeys([...metaKeys]);
    }

    useEffect(() => {
        // keep search filter in sync
        if (metaKeys.toString() !== filterMetaKeys.toString()) {
            setMetaKeys(filterMetaKeys);
        }
    }, [handler.searchUpdated]);

   return <Stack style={{ width: 300, paddingRight: 18 }}>
            <Stack className={hordeClasses.modal}>
                <Stack key="chooser_stream">
                    <StreamChooser />
                </Stack>
                <Stack key="chooser_test">
                    <TestChooser />
                </Stack>
                {!!metaKeys.length && metaKeys.map((key) => <Stack key={`chooser_meta_${key}`}><MetaValueChooser metakey={key} onRemove={updateMetaKey} /></Stack>)}
                <Stack>
                    <MetaKeyChooser key="chooser_meta" onUpdateKey={updateMetaKey} />
                </Stack>
            </Stack>
        </Stack>
});

const TestAutomationSummary: React.FC = () => {

    return <Stack tokens={{ childrenGap: 24 }}>
                <TestSummary handler={handler} />
                {/** Additional or alternate view could be implemented here */}
            </Stack>
}

const TestAutomationPanel: React.FC = observer(() => {

    if (handler.queryLoading) {
        return <Stack horizontalAlign='center' style={{ paddingTop: 24, width: "100%" }} tokens={{childrenGap: 8}}>
                    <Text style={{ fontSize: 24 }}>Loading Data</Text>
                    <Spinner size={SpinnerSize.large} />
                </Stack>
    }

    handler.subscribeToSearch();

    const status = handler.filteredTests;

    return <Stack grow>
                { !status.length &&
                    <Stack grow horizontalAlign='center' style={{ paddingTop: 24 }}>
                        <Text style={{ fontSize: 24 }}>No Results</Text>
                    </Stack>
                }
                { !!status.length &&
                    <TestAutomationSummary />
                }
            </Stack>

});

export const TestAutomationView: React.FC = () => {

    const [searchParams, setSearchParams] = useSearchParams();
    const [initialized, setInitialized] = useState(false);

    useEffect(() => {
        handler.initialize(searchParams.toString(), (search: string) => {setSearchParams(search)}).then(() => {setInitialized(true)});
        return () => {
            handler.clear();
            setInitialized(false); // for dev env
        };
    }, []);

    useEffect(() => {
        initialized && handler.syncSearchParam(searchParams.toString());
    }, [searchParams]);

    const { hordeClasses, modeColors } = getHordeStyling();

    return <Stack className={hordeClasses.horde} key="key_test_automation_hub">
                <TopNav />
                <Breadcrumbs items={[{ text: 'Test Automation Hub' }]} />
                <Stack grow style={{ padding: 12, backgroundColor: modeColors.background, height: 'calc(100vh - 148px)', overflow: 'auto' } } horizontalAlign='center'>
                    {initialized && !!handler.availableStreams.length &&
                        <Stack horizontal grow>
                            <TestAutomationSidebarLeft/>
                            <Stack style={{ minWidth: 1024 }}>
                                <TestAutomationPanel />
                            </Stack>
                        </Stack>
                    }
                </Stack>
            </Stack>
}