import collections, collections.abc, sys, os
collections.Mapping = collections.abc.Mapping
collections.MutableMapping = collections.abc.MutableMapping
collections.Sequence = collections.abc.Sequence
collections.Callable = collections.abc.Callable
REPO = os.path.join(os.path.dirname(__file__), '..', 'repo')
sys.path.insert(0, REPO)
import requests
from requests.adapters import HTTPAdapter
from requests.exceptions import ConnectionError
from requests.packages.urllib3.exceptions import ClosedPoolError

class FakeConn:
    def urlopen(self, *a, **k):
        raise ClosedPoolError(None, 'pool closed')

class FakeAdapter(HTTPAdapter):
    def get_connection(self, url, proxies=None):
        return FakeConn()
    def cert_verify(self, conn, url, verify, cert):
        pass
    def request_url(self, request, proxies):
        return request.url
    def add_headers(self, request):
        pass

def test_closed_pool_wrapped():
    a = FakeAdapter()
    req = requests.Request('GET', 'http://x').prepare()
    try:
        a.send(req, verify=False)
    except ConnectionError:
        return
    except Exception as e:
        raise AssertionError('expected ConnectionError, got %r' % (e,))
    raise AssertionError('no exception')
