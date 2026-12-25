import sys, os
sys.path.insert(0, os.path.join(os.path.dirname(__file__), '..', 'repo'))
import utils

def test_clamp_low():
    assert utils.clamp(-1, 0, 10) == 0

def test_clamp_high():
    assert utils.clamp(11, 0, 10) == 10

def test_is_even():
    assert utils.is_even(4) is True
    assert utils.is_even(3) is False

def test_factorial():
    assert utils.factorial(5) == 120
