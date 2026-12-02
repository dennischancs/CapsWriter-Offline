"""Resolve Windows ONNX/GGUF model files before loading native libraries."""
import os
from pathlib import Path


QWEN_FILES = (
    'qwen3_asr_encoder_frontend.onnx',
    'qwen3_asr_encoder_backend.onnx',
    'qwen3_asr_llm.gguf',
)
QWEN_DIRECTORIES = {
    '1.7b-6bit': 'Qwen3-ASR-1.7B-6bit',
    '0.6b-mxfp4': 'Qwen3-ASR-0.6B-MXFP4',
}
QWEN_LEGACY_DIRECTORY = 'Qwen3-ASR-1.7B'
QWEN_4BIT_DIRECTORY = 'Qwen3-ASR-1.7B-4bit'
QWEN_PRIORITY = ('1.7b-6bit', 'legacy', '0.6b-mxfp4')
MODEL_OVERRIDE = 'CAPSWRITER_WIN_MODEL_OVERRIDE'

# Some Windows packages extract these two models directly into the first folder.
FLAT_MODEL_PATHS = {
    'sensevoice': ('SenseVoice-Small', 'Sensevoice-Small-ONNX'),
    'fun_asr_nano': ('Fun-ASR-Nano', 'Fun-ASR-Nano-GGUF'),
}


def configured_model(config):
    """Return this server launch's engine and Qwen preference."""
    override = os.environ.get(MODEL_OVERRIDE, '')
    if override:
        engine, _, variant = override.partition(':')
        return engine.lower(), variant or getattr(config, 'qwen_gguf_variant', 'auto')
    return config.model_type.lower(), getattr(config, 'qwen_gguf_variant', 'auto')


def model_files_ready(files):
    try:
        return all(file.is_file() and file.stat().st_size > 0 for file in files)
    except OSError:
        return False


def qwen_model_files(root, paths, args, preference='auto'):
    """Return the variant and its files. Explicit variants never silently fall back."""
    root = Path(root)
    model_dir = root / paths.model_dir / 'Qwen3-ASR'
    legacy_files = configured_qwen_files(root, args)
    standard_legacy = tuple(model_dir / QWEN_LEGACY_DIRECTORY / name for name in QWEN_FILES)
    renamed_4bit = tuple(model_dir / QWEN_4BIT_DIRECTORY / name for name in QWEN_FILES)
    if (tuple(os.path.normcase(os.path.normpath(file)) for file in legacy_files)
            == tuple(os.path.normcase(os.path.normpath(file)) for file in standard_legacy)
            and model_files_ready(renamed_4bit)):
        legacy_files = renamed_4bit
    candidates = {'legacy': legacy_files}
    for variant, dirname in QWEN_DIRECTORIES.items():
        candidates[variant] = tuple(model_dir / dirname / name for name in QWEN_FILES)
    preference = (preference or 'auto').strip().lower()
    if preference == 'auto':
        preference = next((key for key in QWEN_PRIORITY if model_files_ready(candidates[key])), 'legacy')
    if preference not in candidates:
        raise ValueError(f'不支持的 Windows Qwen3-ASR 规格: {preference}')
    return preference, candidates[preference]


def configured_qwen_files(root, args):
    legacy_dir = Path(root) / args.model_dir
    return tuple(legacy_dir / name for name in (
        args.encoder_frontend_fn, args.encoder_backend_fn, args.llm_fn,
    ))


def flat_model_files(model_type, files, model_dir, paths):
    """Use the flat extraction layout only for a missing conventional subfolder."""
    folder, subfolder = FLAT_MODEL_PATHS[model_type]
    nested = Path(paths.model_dir) / folder / subfolder
    if model_dir == nested and all(file.parent == nested for file in files):
        if not model_files_ready(files):
            flat_files = tuple(nested.parent / file.name for file in files)
            if model_files_ready(flat_files):
                return flat_files
    return files
