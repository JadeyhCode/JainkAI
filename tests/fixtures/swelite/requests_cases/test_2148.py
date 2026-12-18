import collections, collections.abc, sys, os, socket
collections.Mapping = collections.abc.Mapping
collections.MutableMapping = collections.abc.MutableMapping
collections.Sequence = collections.abc.Sequence
collections.Callable = collections.abc.Callable
REPO = os.path.join(os.path.dirname(__file__), '..', 'repo')
sys.path.insert(0, REPO)
import requests
from requests.exceptions import ConnectionError

class BadRaw:
    def stream(self, *a, **k):
        raise socket.error('reset')
        yield b''

def test_socket_error_wrapped():
    r = requests.Response()
    r.raw = BadRaw()
    try:
        list(r.iter_content(16))
    except ConnectionError:
        return
    except Exception as e:
        raise AssertionError('expected ConnectionError, got %r' % (e,))
    raise AssertionError('no exception')
