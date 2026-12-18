"""JSON на диске: пишем gzip, читаем и gzip, и открытый текст.

Файлы в games/ хранятся gzip-нутыми с обычным именем .json — zcat их
читает напрямую. Читалка смотрит магические байты (1f 8b), поэтому
старые текстовые файлы живы и жмутся при следующем сохранении.
"""
import gzip
import json
from pathlib import Path

_GZIP_MAGIC = b"\x1f\x8b"


def write_json(path, record):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    data = gzip.compress(json.dumps(record, ensure_ascii=False).encode("utf-8"))
    tmp = path.with_suffix(".json.tmp")
    tmp.write_bytes(data)
    tmp.replace(path)


def read_json(path):
    try:
        raw = Path(path).read_bytes()
    except OSError:
        return None
    try:
        if raw[:2] == _GZIP_MAGIC:
            raw = gzip.decompress(raw)
        return json.loads(raw.decode("utf-8"))
    except (OSError, ValueError):
        return None
