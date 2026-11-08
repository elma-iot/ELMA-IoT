import pathlib,sys,unittest
sys.path.insert(0,str(pathlib.Path(__file__).resolve().parents[1]/'scripts'))
from audio_dma_patch import patch_dma_length

class AudioDmaPatch(unittest.TestCase):
    assignment='m_i2s_config.dma_buf_len = (psramFound() ? 512 : 256);'
    def test_upstream_constructor(self):
        self.assertEqual(patch_dma_length(self.assignment).count('elmaAudioDmaLength('),1)
    def test_curated_spk_and_normal_branches(self):
        source='#if defined(APP_SPK_BOARD) // ELMA_SPK_DMA_BOUNDS\n'+self.assignment+'\n#else\n'+self.assignment+'\n#endif'
        patched=patch_dma_length(source)
        self.assertEqual(patched.count('elmaAudioDmaLength('),2)
        self.assertIn('#else',patched)
    def test_unexpected_duplicates_are_rejected(self):
        with self.assertRaises(RuntimeError):patch_dma_length(self.assignment+'\n'+self.assignment)
    def test_changed_upstream_is_rejected(self):
        with self.assertRaises(RuntimeError):patch_dma_length(self.assignment.replace('512','1024'))

if __name__=='__main__':unittest.main()
