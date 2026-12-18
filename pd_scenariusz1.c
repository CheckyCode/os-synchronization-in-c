/*
 * zadanie 1 - pamiec dzielona i semafory
 * SCENARIUSZ 1: konsumenci czytaja naprzemiennie (1, 2, 3, 1, 2, 3, ...)
 *
 * kompilacja: gcc pd_scenariusz1.c -o p1
 * uruchomienie: ./p1   (koniec wpisujemy slowem "koniec" albo ctrl+d)
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/ipc.h>
#include <sys/shm.h>   /* shmget, shmat, shmctl, shmdt */
#include <sys/sem.h>   /* semget, semop, semctl */
#include <sys/wait.h>

#define ROZMIAR 256    /* max dlugosc tekstu w pamieci dzielonej */
#define ILU_KONS 3     /* ilu mamy konsumentow */

/* wersja pod macos: union semun jest juz zdefiniowana w <sys/sem.h>,
   wiec zadnej wlasnej definicji tu nie robimy */

/* to co siedzi w pamieci dzielonej: tekst od producenta + flaga konca */
struct pamiec {
    char tekst[ROZMIAR];
    int koniec;        /* 0 = dzialamy dalej, 1 = producent skonczyl */
};

static int semid;      /* id zbioru semaforow */
static int shmid;      /* id pamieci dzielonej */

/*
 * semafory (jeden zbior, 4 semafory):
 *   sem 0 -> "producent moze pisac"  (start 1)
 *   sem 1 -> "konsument 1 moze czytac" (start 0)
 *   sem 2 -> "konsument 2 moze czytac" (start 0)
 *   sem 3 -> "konsument 3 moze czytac" (start 0)
 */

/* funkcja pomocnicza do semop: wartosc -1 to P (opusc), +1 to V (podnies) */
static void sem_op(int nr, int wartosc)
{
    struct sembuf sb;
    sb.sem_num = nr;
    sb.sem_op = wartosc;
    sb.sem_flg = 0;
    /* petla bo semop moze zostac przerwany sygnalem (EINTR) i trzeba ponowic */
    while (semop(semid, &sb, 1) == -1) {
        if (errno != EINTR) {
            perror("semop");
            exit(1);
        }
    }
}

#define P(n) sem_op((n), -1)
#define V(n) sem_op((n), 1)

/* kod konsumenta o numerze nr (1..3) */
static void konsument(int nr, struct pamiec *p)
{
    while (1) {
        P(nr);                       /* czekam az producent da mi znac ze to moja kolej */
        if (p->koniec)               /* jak producent skonczyl to wychodze */
            break;
        printf("Konsument %d (%d) odczytalem %s\n", nr, getpid(), p->tekst);
        fflush(stdout);
        V(0);                        /* oddaje producentowi, moze pisac nastepny tekst */
    }
    shmdt(p);                        /* odlaczam pamiec dzielona */
    exit(0);
}

int main(void)
{
    struct pamiec *p;
    union semun arg;
    pid_t pid[ILU_KONS];
    char bufor[ROZMIAR];
    int i;

    /* kolejnosc w jakiej producent budzi konsumentow - scenariusz 1: po kolei 1,2,3 */
    int kolejnosc[] = {1, 2, 3};
    int dl_kolejnosci = 3;
    int idx = 0;

    /* 1. tworzymy pamiec dzielona (IPC_PRIVATE bo dzieci dziedzicza po fork) */
    shmid = shmget(IPC_PRIVATE, sizeof(struct pamiec), IPC_CREAT | 0600);
    if (shmid == -1) { perror("shmget"); exit(1); }

    /* 2. podlaczamy pamiec do przestrzeni adresowej procesu */
    p = (struct pamiec *) shmat(shmid, NULL, 0);
    if (p == (void *) -1) { perror("shmat"); exit(1); }
    p->koniec = 0;
    p->tekst[0] = '\0';

    /* 3. tworzymy 4 semafory */
    semid = semget(IPC_PRIVATE, 4, IPC_CREAT | 0600);
    if (semid == -1) { perror("semget"); exit(1); }

    /* 4. ustawiamy wartosci poczatkowe: producent 1, reszta 0 */
    arg.val = 1;
    semctl(semid, 0, SETVAL, arg);
    arg.val = 0;
    for (i = 1; i <= ILU_KONS; i++)
        semctl(semid, i, SETVAL, arg);

    /* 5. tworzymy 3 konsumentow (procesy potomne) */
    for (i = 0; i < ILU_KONS; i++) {
        pid[i] = fork();
        if (pid[i] == -1) { perror("fork"); exit(1); }
        if (pid[i] == 0)
            konsument(i + 1, p);     /* dziecko nigdy nie wraca z tej funkcji */
    }

    /* 6. producent (proces macierzysty) */
    while (1) {
        P(0);                                    /* czekam az konsument skonczy czytac */
        printf("Podaj tekst (%d): ", getpid()); /* w nawiasie pid producenta */
        fflush(stdout);
        if (fgets(bufor, ROZMIAR, stdin) == NULL) {      /* ctrl+d */
            printf("\n");
            break;
        }
        bufor[strcspn(bufor, "\n")] = '\0';              /* wyrzucam enter z konca */
        if (strcmp(bufor, "koniec") == 0)
            break;
        strcpy(p->tekst, bufor);                 /* wpisuje do pamieci dzielonej */
        V(kolejnosc[idx]);                       /* budze konsumenta ktory ma teraz kolej */
        idx = (idx + 1) % dl_kolejnosci;         /* nastepny w kolejce */
    }

    /* 7. konczymy: ustawiam flage i budze wszystkich konsumentow zeby sie zakonczyli */
    p->koniec = 1;
    for (i = 1; i <= ILU_KONS; i++)
        V(i);
    for (i = 0; i < ILU_KONS; i++)
        waitpid(pid[i], NULL, 0);                /* czekam na dzieci zeby nie byly zombie */

    /* 8. sprzatanie - odlaczam i usuwam pamiec oraz semafory */
    shmdt(p);
    shmctl(shmid, IPC_RMID, NULL);
    semctl(semid, 0, IPC_RMID);
    return 0;
}
