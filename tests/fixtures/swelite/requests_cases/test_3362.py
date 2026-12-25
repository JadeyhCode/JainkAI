import collections, collections.abc, sys, os, io
collections.Mapping = collections.abc.Mapping
collections.MutableMapping = collections.abc.MutableMapping
collections.Sequence = collections.abc.Sequence
collections.Callable = collections.abc.Callable
REPO = os.path.join(os.path.dirname(__file__), '..', 'repo')
sys.path.insert(0, REPO)
import requests

def test_decode_unicode_none_encoding():
    # 用已缓冲的内容，避免 apparent_encoding 反过来消费 raw 导致空迭代
    r = requests.Response()
    r.raw = io.BytesIO(b'the content')
    r._content = b'the content'
    r._content_consumed = True
    r.encoding = None
    chunks = list(r.iter_content(decode_unicode=True))
    assert chunks and all(isinstance(c, str) for c in chunks), chunks

def test_explicit_encoding_respected():
    # 显式 encoding 时必须用它解码，不能被 apparent_encoding 覆盖
    r = requests.Response()
    r._content = b'\xff\xfeh\x00i\x00'
    r._content_consumed = True
    r.encoding = 'utf-16'
    chunks = list(r.iter_content(decode_unicode=True))
    assert ''.join(chunks) == 'hi', chunks
