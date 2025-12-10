// Copyright Epic Games, Inc. All Rights Reserved.

export const copyToClipboard = (value: string | undefined) => {

    if (!value) {
        return;
    }

    const el = document.createElement('textarea');
    el.value = value;
    document.body.appendChild(el);
    el.select();
    document.execCommand('copy');
    document.body.removeChild(el);
}

// New version of copy to clipboard utility function, using modern method and returning results, to enable accurate feedback in the UI.
// Should eventually replace copyToClipboard.
export const copyToClipboardAsync = async (value: string | undefined): Promise<boolean> => {

    if (!value) {
        return false;
    }

    try {
        await navigator.clipboard.writeText(value);
    } catch (reason) {
        console.log(`Failed to copy '${value}' to clipboard: ${reason}`);
        return false;
    }

    return true;
}
