import sys, os
sys.path.insert(0, os.path.join(os.path.dirname(__file__), '..', 'repo'))
import calc

def test_add():
    assert calc.add(2, 3) == 5

def test_mean():
    assert calc.mean([2, 4, 6]) == 4

def test_mean_empty():
    assert calc.mean([]) == 0

def test_first_empty():
    assert calc.first([]) is None

def test_pair():
    assert calc.average_pair([4, 8]) == 6

def test_sum_to():
    assert calc.sum_to(5) == 15

def test_is_positive_zero():
    assert calc.is_positive(0) is False
