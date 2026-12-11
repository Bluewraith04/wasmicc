#include <stdint.h>
#include <wasmicc.h>

struct Pair {
    int32_t a;
    int32_t b;
};

static int32_t add_pair(const struct Pair *p)
{
    return p->a + p->b;
}

static void bump(int32_t *x, int32_t delta)
{
    *x += delta;
}

WASMICC_EXPORT("smoke_main")
int32_t smoke_main(void)
{
    struct Pair p;
    int32_t arr[4];
    int32_t sum = 0;
    int32_t i;

    p.a = 10;
    p.b = 20;
    bump(&p.a, 5);

    for (i = 0; i < 4; i++) {
        arr[i] = i + 1;
    }

    i = 0;
    while (i < 4) {
        if (i == 2) {
            i++;
            continue;
        }
        sum += arr[i];
        i++;
    }

    return add_pair(&p) + sum + (int32_t)sizeof(struct Pair);
}
