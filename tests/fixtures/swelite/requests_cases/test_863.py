import collections, collections.abc, sys, os
collections.Mapping = collections.abc.Mapping
collections.MutableMapping = collections.abc.MutableMapping
collections.Sequence = collections.abc.Sequence
collections.Callable = collections.abc.Callable
REPO = os.path.join(os.path.dirname(__file__), '..', 'repo')
sys.path.insert(0, REPO)
from requests.models import Request

def h1(r): return r
def h2(r): return r

def test_register_hook_list():
    r = Request()
    r.register_hook('response', [h1, h2])
    assert len(r.hooks['response']) == 2
