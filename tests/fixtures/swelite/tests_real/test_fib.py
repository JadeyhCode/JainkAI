import os, importlib.util
HERE = os.path.dirname(__file__)
REPO = os.path.join(HERE, '..', 'repo')
spec = importlib.util.spec_from_file_location("bench_fib", os.path.join(REPO, 'bench_fib.py'))
src = open(os.path.join(REPO, 'bench_fib.py')).read().split('print(')[0]
m = importlib.util.module_from_spec(spec)
exec(compile(src, 'bench_fib.py', 'exec'), m.__dict__)

def test_fib_0(): assert m.fib(0) == 0
def test_fib_1(): assert m.fib(1) == 1
def test_fib_5(): assert m.fib(5) == 5
