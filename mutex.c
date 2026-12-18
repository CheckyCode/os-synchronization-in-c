/*
 * zadanie 2 - watki, zamki (mutex) i zmienne warunkowe
 *
 * T1 czyta wiersz z pliku wejsciowego -> wpisuje do BUF
 * T2 bierze z BUF, szyfruje (xor z kluczem, wynik w hex) -> wpisuje do SZYFR
 * T3 bierze z SZYFR -> zapisuje do pliku wyjsciowego
 *
 * kompilacja: gcc mutex_zad2.c -o mutex -pthread
 * uruchomienie: ./mutex
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>

#define DL 256                 /* max dlugosc wiersza */
#define PLIK_WE "wejscie.txt"
#define PLIK_WY "wyjscie.txt"

/*
 * BUF i SZYFR to ten sam typ: jednoelementowy bufor (miesci 1 wiersz).
 * kazdy ma swoj zamek i dwie zmienne warunkowe:
 *   cond_pelny - "w buforze jest cos do odczytu" (czeka na to konsument)
 *   cond_pusty - "bufor jest pusty, mozna pisac" (czeka na to producent)
 */
typedef struct {
    char dane[DL * 2 + 1];     /* *2 bo szyfrogram w hex jest 2x dluzszy */
    int nr;                    /* numer wiersza */
    int pelny;                 /* 1 = cos tu jest, 0 = pusto */
    int koniec;                /* 1 = to znacznik konca danych */
    pthread_mutex_t zamek;
    pthread_cond_t cond_pelny;
    pthread_cond_t cond_pusty;
} bufor_t;

static bufor_t BUF = {
    .zamek = PTHREAD_MUTEX_INITIALIZER,
    .cond_pelny = PTHREAD_COND_INITIALIZER,
    .cond_pusty = PTHREAD_COND_INITIALIZER
};
static bufor_t SZYFR = {
    .zamek = PTHREAD_MUTEX_INITIALIZER,
    .cond_pelny = PTHREAD_COND_INITIALIZER,
    .cond_pusty = PTHREAD_COND_INITIALIZER
};

static FILE *plik_we;
static FILE *plik_wy;
static const char KLUCZ[] = "WAT2026";   /* klucz do xor */

/* wpisanie do bufora: czekam az bedzie pusty, wpisuje, daje znac ze jest pelny */
static void wstaw(bufor_t *b, const char *tekst, int nr, int koniec)
{
    pthread_mutex_lock(&b->zamek);
    while (b->pelny)                                   /* while a nie if - na wypadek falszywego obudzenia */
        pthread_cond_wait(&b->cond_pusty, &b->zamek);  /* zwalnia zamek i usypia, po obudzeniu znowu bierze zamek */
    strcpy(b->dane, tekst);
    b->nr = nr;
    b->koniec = koniec;
    b->pelny = 1;
    pthread_cond_signal(&b->cond_pelny);               /* budze konsumenta tego bufora */
    pthread_mutex_unlock(&b->zamek);
}

/* pobranie z bufora: czekam az bedzie pelny, kopiuje do siebie, daje znac ze jest pusty */
static int pobierz(bufor_t *b, char *tekst, int *nr)
{
    int k;
    pthread_mutex_lock(&b->zamek);
    while (!b->pelny)
        pthread_cond_wait(&b->cond_pelny, &b->zamek);
    strcpy(tekst, b->dane);
    *nr = b->nr;
    k = b->koniec;
    b->pelny = 0;
    pthread_cond_signal(&b->cond_pusty);               /* budze producenta tego bufora */
    pthread_mutex_unlock(&b->zamek);
    return k;                                          /* zwraca 1 jesli to koniec danych */
}

/* szyfr: xor kazdego znaku z kluczem, wynik zapisany jako hex (zeby byly drukowalne znaki) */
static void szyfruj(const char *we, char *wy)
{
    size_t i, dl = strlen(we), dk = strlen(KLUCZ);
    for (i = 0; i < dl; i++)
        sprintf(wy + 2 * i, "%02X", (unsigned char)(we[i] ^ KLUCZ[i % dk]));
    wy[2 * dl] = '\0';
}

/* ---------- watek T1 ---------- */
static void *watek1(void *arg)
{
    char wiersz[DL];
    int nr = 0;
    (void) arg;

    while (fgets(wiersz, DL, plik_we) != NULL) {
        wiersz[strcspn(wiersz, "\n")] = '\0';
        nr++;
        printf("Nr.T1 (%lu, %d): Odczytałem wiersz [%d] z pliku wejściowego: %s\n",
               (unsigned long) pthread_self(), getpid(), nr, wiersz);
        wstaw(&BUF, wiersz, nr, 0);
        printf("Nr.T1 (%lu, %d): Zapisałem wiersz [%d] do BUF: %s\n",
               (unsigned long) pthread_self(), getpid(), nr, wiersz);
    }
    wstaw(&BUF, "", 0, 1);        /* koniec pliku -> wysylam znacznik konca */
    return NULL;
}

/* ---------- watek T2 ---------- */
static void *watek2(void *arg)
{
    char wiersz[DL * 2 + 1];
    char szyfr[DL * 2 + 1];
    int nr;
    (void) arg;

    while (1) {
        if (pobierz(&BUF, wiersz, &nr)) {      /* dostalem znacznik konca */
            wstaw(&SZYFR, "", 0, 1);           /* przekazuje go dalej do T3 */
            break;
        }
        printf("Nr.T2 (%lu, %d): Odczytałem wiersz [%d] z BUF: %s\n",
               (unsigned long) pthread_self(), getpid(), nr, wiersz);
        szyfruj(wiersz, szyfr);                /* szyfrowanie poza zamkiem - T1 i T3 moga w tym czasie pracowac */
        printf("Nr.T2 (%lu, %d): Zaszyfrowałem wiersz [%d] : %s\n",
               (unsigned long) pthread_self(), getpid(), nr, szyfr);
        wstaw(&SZYFR, szyfr, nr, 0);
        printf("Nr.T2 (%lu, %d): Zapisałem wiersz [%d] do SZYFR: %s\n",
               (unsigned long) pthread_self(), getpid(), nr, szyfr);
    }
    return NULL;
}

/* ---------- watek T3 ---------- */
static void *watek3(void *arg)
{
    char szyfr[DL * 2 + 1];
    int nr;
    (void) arg;

    while (1) {
        if (pobierz(&SZYFR, szyfr, &nr))
            break;
        printf("Nr.T3 (%lu, %d): Odczytałem wiersz [%d] z SZYFR: %s\n",
               (unsigned long) pthread_self(), getpid(), nr, szyfr);
        fprintf(plik_wy, "%s\n", szyfr);
        fflush(plik_wy);
        printf("Nr.T3 (%lu, %d): Zapisałem wiersz [%d] do pliku wyjściowego: %s\n",
               (unsigned long) pthread_self(), getpid(), nr, szyfr);
    }
    return NULL;
}

int main(void)
{
    pthread_t t1, t2, t3;

    plik_we = fopen(PLIK_WE, "r");
    if (plik_we == NULL) { perror("fopen wejscie"); return 1; }
    plik_wy = fopen(PLIK_WY, "w");
    if (plik_wy == NULL) { perror("fopen wyjscie"); return 1; }

    pthread_create(&t1, NULL, watek1, NULL);
    pthread_create(&t2, NULL, watek2, NULL);
    pthread_create(&t3, NULL, watek3, NULL);

    pthread_join(t1, NULL);          /* czekam az wszystkie skoncza */
    pthread_join(t2, NULL);
    pthread_join(t3, NULL);

    pthread_mutex_destroy(&BUF.zamek);
    pthread_mutex_destroy(&SZYFR.zamek);
    pthread_cond_destroy(&BUF.cond_pelny);
    pthread_cond_destroy(&BUF.cond_pusty);
    pthread_cond_destroy(&SZYFR.cond_pelny);
    pthread_cond_destroy(&SZYFR.cond_pusty);
    fclose(plik_we);
    fclose(plik_wy);
    return 0;
}
