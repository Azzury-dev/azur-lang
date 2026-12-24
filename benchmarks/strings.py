# Many small strings, then a long string built line by line.
def label(n):
    return "article-" + str(n % 1000) + "/" + str(n)


def main():
    bytes = 0
    equal = 0
    previous = ""
    for i in range(1, 2000001):
        text = label(i)
        bytes += len(text)
        if text == label(i - i % 7):
            equal += 1
        if len(text) > len(previous):
            previous = text
    print(bytes)
    print(equal)
    print(previous)

    report = ""
    for i in range(1, 20001):
        report = report + str(i) + "\n"
    print(len(report))


main()
