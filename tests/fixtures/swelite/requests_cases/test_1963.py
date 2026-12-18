import collections, collections.abc, sys, os
collections.Mapping = collections.abc.Mapping
collections.MutableMapping = collections.abc.MutableMapping
collections.Sequence = collections.abc.Sequence
collections.Callable = collections.abc.Callable
REPO = os.path.join(os.path.dirname(__file__), '..', 'repo')
sys.path.insert(0, REPO)
import requests
from requests.sessions import SessionRedirectMixin
from requests.structures import CaseInsensitiveDict

class RedirectSession(SessionRedirectMixin):
    def __init__(self, order):
        self.redirects = list(order)
        self.calls = []
        self.max_redirects = 30
        self.cookies = {}
        self.trust_env = False
    def send(self, *args, **kwargs):
        self.calls.append(args[0])
        return self.build_response()
    def build_response(self):
        r = requests.Response()
        r.status_code = self.redirects.pop(0) if self.redirects else 200
        r.headers = CaseInsensitiveDict({'Location': '/'})
        r.raw = FakeRaw()
        r.request = self.calls[-1]
        return r

class FakeRaw:
    def release_conn(self): pass

def test_redirect_chain_keeps_get():
    # 303 之后 307 必须沿用 GET（原实现每轮从原始 POST 复制）
    s = RedirectSession([307])
    prep = requests.Request('POST', 'http://httpbin.org/post').prepare()
    resp = requests.Response()
    resp.status_code = 303
    resp.headers = CaseInsensitiveDict({'Location': '/'})
    resp.raw = FakeRaw()
    resp.request = prep
    methods = [r.request.method for r in s.resolve_redirects(resp, prep)]
    assert methods == ['GET', 'GET'], methods

def test_307_after_post_stays_post():
    # 307 应保留 POST，防止把 307 无条件改 GET
    s = RedirectSession([200])
    prep = requests.Request('POST', 'http://httpbin.org/post').prepare()
    resp = requests.Response()
    resp.status_code = 307
    resp.headers = CaseInsensitiveDict({'Location': '/'})
    resp.raw = FakeRaw()
    resp.request = prep
    methods = [r.request.method for r in s.resolve_redirects(resp, prep)]
    assert methods == ['POST'], methods
