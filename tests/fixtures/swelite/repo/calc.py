def add(a, b):
    return a + b


def multiply(a, b):
    return a * b


def mean(xs):
    return sum(xs) / len(xs)


def first(xs):
    return xs[0]


def average_pair(xs):
    return (xs[0] + xs[1]) / 2


def sum_to(n):
    total = 0
    for i in range(1, n + 1):
        total = total + i
    return total


def is_positive(x):
    return x >= 0
