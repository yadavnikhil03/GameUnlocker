import { state } from './state.js';

// Keep in step with kGpuFamilies in cpp/GpuHook.cpp.
const FAMILIES = ['Adreno', 'Mali', 'PowerVR', 'Xclipse'];

const familyOf = renderer => FAMILIES.find(family => renderer?.includes(family));

export const realGpu = () => familyOf(state.device?.gpu);

// A game told about a GPU from another family crashes, so the module refuses that.
// If the real GPU is unknown the module decides on its own when the game starts.
export const canShowGpu = renderer => !realGpu() || realGpu() === familyOf(renderer);
