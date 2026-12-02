import runpy
from pathlib import Path
from tempfile import TemporaryDirectory
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch

import batch_transcribe as batch
from core.tools.config_form import apply_one


resolver = runpy.run_path(str(Path(__file__).resolve().parents[1] / 'core/server/engines/windows_models.py'))
resolve_qwen = resolver['qwen_model_files']
qwen_files = resolver['QWEN_FILES']


class WindowsModelCatalogTest(unittest.TestCase):
    def test_renamed_4bit_is_used_for_explicit_and_automatic_legacy_selection(self):
        with TemporaryDirectory() as temp:
            root = Path(temp)
            paths = SimpleNamespace(model_dir=Path('models'))
            qwen = paths.model_dir / 'Qwen3-ASR'
            args = SimpleNamespace(model_dir=qwen / 'Qwen3-ASR-1.7B', encoder_frontend_fn=qwen_files[0],
                                   encoder_backend_fn=qwen_files[1], llm_fn=qwen_files[2])
            renamed = tuple(root / qwen / 'Qwen3-ASR-1.7B-4bit' / name for name in qwen_files)
            renamed[0].parent.mkdir(parents=True)
            for file in renamed:
                file.write_bytes(b'weights')
            config = root / 'config_server.py'
            config.write_text("model_type = 'qwen_asr'\n", encoding='utf-8')
            overlay = Path(batch.__file__).resolve().parent
            with (patch.object(batch, 'ROOT', root),
                  patch.object(batch, 'bundled_windows_server_overlay', return_value=overlay),
                  patch.dict('sys.modules', {'config_server': SimpleNamespace(ModelPaths=paths, Qwen3ASRGGUFArgs=args)})):
                for choice in ('qwen_asr:auto', 'qwen_asr:legacy'):
                    self.assertEqual(resolve_qwen(root, paths, args, choice.split(':')[1]), ('legacy', renamed))
                    for installed in (False, True):
                        with patch.object(batch, 'windows_model_runtime', return_value=installed):
                            self.assertEqual(batch.windows_gui_server_model(choice), ('qwen_asr:legacy', overlay))
                renamed[-1].write_bytes(b'')
                self.assertEqual(resolve_qwen(root, paths, args, 'legacy')[1][-1], root / args.model_dir / args.llm_fn)

    def test_default_finds_complete_weights_and_explicit_choice_does_not_fall_back(self):
        with TemporaryDirectory() as temp:
            root = Path(temp)
            paths = SimpleNamespace(model_dir=Path('custom模型'))
            args = SimpleNamespace(model_dir=Path('legacy'), encoder_frontend_fn='frontend.onnx',
                                   encoder_backend_fn='backend.onnx', llm_fn='decoder.gguf')
            candidates = {}
            for variant in ('legacy', '0.6b-mxfp4', '1.7b-6bit'):
                selected, files = resolve_qwen(root, paths, args, variant)
                self.assertEqual(selected, variant)
                candidates[variant] = files
            for variant in ('0.6b-mxfp4', 'legacy', '1.7b-6bit'):
                files = candidates[variant]
                files[0].parent.mkdir(parents=True)
                for file in files:
                    file.write_bytes(b'weights')
                self.assertEqual(resolve_qwen(root, paths, args)[0], variant)
            self.assertEqual(tuple(file.name for file in candidates['1.7b-6bit']), qwen_files)
            candidates['1.7b-6bit'][-1].write_bytes(b'')
            self.assertEqual(resolve_qwen(root, paths, args)[0], 'legacy')
            self.assertEqual(resolve_qwen(root, paths, args, '1.7b-6bit')[1], candidates['1.7b-6bit'])

    def test_explicit_choice_keeps_mlx_setting_and_refuses_unpatched_runtime(self):
        text = "class ServerConfig:\n    model_type = 'qwen_asr'\n    qwen_mlx_variant = '1.7b-8bit'\n"
        with TemporaryDirectory() as temp:
            root = Path(temp)
            config = root / 'config_server.py'
            config.write_text(text, encoding='utf-8')
            restart = Mock()
            with self.assertRaises(RuntimeError):
                batch.apply_windows_model_choice('qwen_asr:0.6b-mxfp4', config, restart)
            self.assertEqual(config.read_text(encoding='utf-8'), text)
            restart.assert_not_called()

            marker = root / 'core/server/engines/windows_models.py'
            marker.parent.mkdir(parents=True)
            marker.touch()
            batch.apply_windows_model_choice('qwen_asr', config)
            self.assertEqual(config.read_text(encoding='utf-8'), text)
            batch.apply_windows_model_choice('qwen_asr:0.6b-mxfp4', config, restart,
                                             loaded_model='qwen_asr:1.7b-6bit')
            restart.assert_called_once()
            updated = config.read_text(encoding='utf-8')
            self.assertIn("qwen_gguf_variant = '0.6b-mxfp4'", updated)
            self.assertIn("qwen_mlx_variant = '1.7b-8bit'", updated)

    def test_settings_can_add_the_variant_to_an_existing_config(self):
        text = "class ServerConfig:\n    model_type = 'qwen_asr'\n\nclass ModelPaths:\n    pass\n"
        updated = apply_one(text, 'ServerConfig.qwen_gguf_variant', '1.7b-6bit')
        ns = {}
        exec(compile(updated, 'config_server.py', 'exec'), ns)
        self.assertEqual(ns['ServerConfig'].qwen_gguf_variant, '1.7b-6bit')
        self.assertFalse(hasattr(ns['ModelPaths'], 'qwen_gguf_variant'))

    def test_per_launch_switch_keeps_config_and_reuses_the_new_model(self):
        with TemporaryDirectory() as temp:
            root = Path(temp)
            config = root / 'config_server.py'
            original = "class ServerConfig:\n    model_type = 'qwen_asr'\n    qwen_gguf_variant = '1.7b-6bit'\n"
            config.write_text(original, encoding='utf-8')
            marker = root / 'core/server/engines/windows_models.py'
            marker.parent.mkdir(parents=True)
            marker.touch()
            restart = Mock()
            batch.apply_windows_model_choice('qwen_asr:0.6b-mxfp4', config, restart,
                                             loaded_model='qwen_asr:1.7b-6bit', persist=False)
            batch.apply_windows_model_choice('qwen_asr:0.6b-mxfp4', config, restart,
                                             loaded_model='qwen_asr:0.6b-mxfp4', persist=False)
            restart.assert_called_once()
            self.assertEqual(config.read_text(encoding='utf-8'), original)

            prefs = SimpleNamespace(model_type='qwen_asr', qwen_gguf_variant='1.7b-6bit')
            with patch.dict('os.environ', {resolver['MODEL_OVERRIDE']: 'qwen_asr:auto'}):
                self.assertEqual(resolver['configured_model'](prefs), ('qwen_asr', 'auto'))
