# Sieve of prime numbers, matrix product and quicksort.
def count_primes(limit):
    prime = []
    for i in range(limit + 1):
        prime.append(i > 1)
    total = 0
    for i in range(2, limit + 1):
        if prime[i]:
            total += 1
            for multiple in range(i * i, limit + 1, i):
                prime[multiple] = False
    return total


def matrix(n, seed):
    return [[float((i * seed + j) % 10) for j in range(1, n + 1)] for i in range(1, n + 1)]


def multiply(a, b):
    result = []
    for i in range(len(a)):
        line = []
        for j in range(len(b[0])):
            sum = 0.0
            for k in range(len(b)):
                sum += a[i][k] * b[k][j]
            line.append(sum)
        result.append(line)
    return result


def sort(t, start, finish):
    if start >= finish:
        return
    pivot = t[(start + finish) // 2]
    i = start
    j = finish
    while i <= j:
        while t[i] < pivot:
            i += 1
        while t[j] > pivot:
            j -= 1
        if i <= j:
            t[i], t[j] = t[j], t[i]
            i += 1
            j -= 1
    sort(t, start, j)
    sort(t, i, finish)


def main():
    print(count_primes(5000000))

    c = multiply(matrix(300, 3), matrix(300, 7))
    print(int(c[0][0] + c[149][199] + c[299][299]))

    t = []
    x = 42
    for _ in range(1000000):
        x = (x * 16807) % 2147483647
        t.append(x)
    sort(t, 0, len(t) - 1)
    print(t[0])
    print(t[499999])


main()
