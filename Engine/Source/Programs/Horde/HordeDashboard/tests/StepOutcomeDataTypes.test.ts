import { describe, it, expect } from 'vitest';
import { encodeStepName } from '../src/components/buildhealth/stepoutcome/StepOutcomeDataTypes';


// Mock object type
type StepOutcomeTableEntry = {
    streamId: string;
    stepResponse: {
        name: string;
    };
};

const KEY_SEPARATOR = "_";

describe('encodeStepName', () => {
    it('Should encode the step name correctly', () => {
        const mockEntry: StepOutcomeTableEntry = {
            streamId: 'STREAM1',
            stepResponse: { name: 'StepA' }
        };
        
        const result = encodeStepName(mockEntry as any);

        expect(result).toBe('stream1::stepa'); // streamId + KEY_SEPARATOR + stepResponse.name, lowercased
    });
});