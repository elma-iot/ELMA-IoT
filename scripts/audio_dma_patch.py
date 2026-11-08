"""Apply the same DAC DMA policy to upstream and curated audio libraries."""
import re


def patch_dma_length(text):
    pattern = r'm_i2s_config\.dma_buf_len\s*=\s*\(psramFound\(\)\s*\?\s*512\s*:\s*256\);'
    # Some cached 2.0.6 copies have separate SPK and ordinary constructor
    # branches. Both must receive the policy; an unexpected layout still fails.
    branch = r'#if defined\(APP_SPK_BOARD\) // ELMA_SPK_DMA_BOUNDS\s+' + pattern + r'\s*#else\s+' + pattern + r'\s*#endif'
    expected = 2 if re.search(branch, text) else 1
    patched, count = re.subn(pattern, 'm_i2s_config.dma_buf_len = elmaAudioDmaLength((psramFound()?512:256),internalDAC);', text)
    if count != expected:
        raise RuntimeError(f'Unexpected DMA frame length assignments: {count} (expected {expected})')
    return patched
