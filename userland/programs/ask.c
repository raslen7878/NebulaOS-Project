#include <stdio.h>
#include <stdlib.h>

int main(void)
{
    char name[64], num[16];
    int sum = 0;

    printf("What is your name? ");
    if (!readline(name, sizeof(name)))
        return 1;
    printf("Hello %s! Type numbers, then an empty line.\n", name);
    while (readline(num, sizeof(num)) && num[0])
        sum += atoi(num);
    printf("Sum: %d\n", sum);
    return 0;
}
