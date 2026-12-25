import collections, collections.abc, sys, os
collections.Mapping = collections.abc.Mapping
collections.MutableMapping = collections.abc.MutableMapping
collections.Sequence = collections.abc.Sequence
collections.Callable = collections.abc.Callable
REPO = os.path.join(os.path.dirname(__file__), '..', 'repo')
sys.path.insert(0, REPO)
from requests.sessions import Session

class Dummy:
    def send(self, request, **kw):
        self.method = request.method
        raise RuntimeError('stop')

def test_request_bytes_method():
    s = Session(); s.adapters.clear(); s.mount('http://', Dummy())
    try: s.request(b'GET', 'http://x')
    except RuntimeError: pass
    except Exception: pass
    assert s.get_adapter('http://x').method == 'GET'
