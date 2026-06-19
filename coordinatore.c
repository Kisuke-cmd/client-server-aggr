#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <signal.h>
#include <time.h>
#include <errno.h>

#define PORTA 8080
#define LOG_FILE "aggregatore.log"
#define MAX_LOG_SIZE 10240 // 10 KB per testare facilmente la rotazione

// Variabili globali per i Signal Handler
volatile sig_atomic_t server_running = 1; //garantiamo atomicità con sig_atomic_t per la variabile di controllo del ciclo principale 
// per renderla aggiornabile in un singolo colpo di clock

int server_fd = -1;
int current_producer_id = -1; // Usata dal processo figlio per il SIGPIPE

//funzioni get_timestamp e scrivi_log per la gestione dei log

// Ottiene il timestamp formattato, ci serve semplicemente per avere il tempo leggibile nei log
void get_timestamp(char *buffer, size_t size) {
    time_t now = time(NULL);
    struct tm *t = localtime(&now);
    strftime(buffer, size, "%Y-%m-%d %H:%M:%S", t);
}

// Scrive nel file in mutua esclusione usando fcntl()
void scrivi_log(int id, const char *dato) {
    //Apre il file (se non esiste lo crea, in modalità APPEND) tramite l operatore or 
    int fd = open(LOG_FILE, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd == -1) {
        perror("Errore apertura log");
        return; //qui semplicemente gestiamo l errore di apertura del file dato che ritornerebbe -1 
    }

    // Prepara la struttura per il LOCK di Scrittura (Esclusivo)
    struct flock lock;
    memset(&lock, 0, sizeof(lock));
    lock.l_type = F_WRLCK;    // Write Lock esclusivo, se lo ottiene un processo, gli altri devono aspettare
    lock.l_whence = SEEK_SET; // Blocca tutto il file dall inizio alla fine
    lock.l_start = 0;
    lock.l_len = 0;

    //la struct flock è usata per specificare:
    // - il tipo di lock (F_WRLCK per scrittura), 
    // - la posizione del lock (-l_whence(da dove iniziare a contare), 
    //                          -l_start, 
    //                          - l_len) e l_pid ovvero l id del processo che ha il blocco. 
    // 
    // In questo caso, stiamo bloccando tutto il file (l_start=0, l_len=0) a partire dall'inizio (l_whence=SEEK_SET).

    // Richiede il Lock (F_SETLKW (file set lock wait) è bloccante: attende se il file è occupato)
    fcntl(fd, F_SETLKW, &lock);

    //Scrive fisicamente i dati
    char timestamp[64];
    get_timestamp(timestamp, sizeof(timestamp)); //ci ricava il timestamp 
    
    char buffer_out[256];
    snprintf(buffer_out, sizeof(buffer_out), "[%s, %d, %s]\n", timestamp, id, dato); //crea la stringa da scrivere nel log
    write(fd, buffer_out, strlen(buffer_out)); //la scrive

    // Rilascia il Lock
    lock.l_type = F_UNLCK;
    fcntl(fd, F_SETLK, &lock);

    // Chiude il file descriptor
    close(fd);
}

//HANDLERS 

// SIGINT: Terminazione controllata (Eseguito dal Padre) quando facciamo CTRL+C blocchiamo il ciclo principale e chiudiamo la socket server_fd
void sigint_handler(int signum) {
    (void)signum;
    server_running = 0; 
    if (server_fd != -1) {
        close(server_fd); // Ferma la accept()
    }
}

// SIGALRM: serve per creare il nuovo file di log quando il vecchio supera la dimensione massima
void sigalrm_handler(int signum) {
    (void)signum;
    struct stat st; //questa struct ci permette di leggere i metadati del file (dimensione, permessi, ecc.)
    
    // Controlla il peso del file
    if (stat(LOG_FILE, &st) == 0 && st.st_size >= MAX_LOG_SIZE) { //lrggiamo i metadati del file (la dimensione ci interessa) e se supera la dim del file:
        char nuovo_nome[128]; //variabile per il nuovo nome del file di log
        char time_str[64]; //variabile per il timestamp
        get_timestamp(time_str, sizeof(time_str));
        
        // Sostituisce gli spazi per non avere nomi di file problematici
        for(int i=0; time_str[i]; i++) if(time_str[i] == ' ') time_str[i] = '_';
        
        snprintf(nuovo_nome, sizeof(nuovo_nome), "aggregatore_%s.log", time_str); //lo rinomina uguale ma con il timestamp
        rename(LOG_FILE, nuovo_nome); //rename il file di log corrente
        printf("\n[SISTEMA] nuovo log creato: salvato come %s\n", nuovo_nome);
    }
    
    // Ricarica la sveglia
    alarm(5); 
}

// SIGPIPE: Disconnessione improvvisa del client (Eseguito dal Figlio)
void sigpipe_handler(int signum) {
    (void)signum;
    if (current_producer_id != -1) {
        scrivi_log(current_producer_id, "\"DISCONNECT\"");
    }
    exit(EXIT_FAILURE); // Il figlio muore perché la connessione è rotta
}

// SIGCHLD: Mietitore di Zombie (Eseguito dal Padre in background)
void sigchld_handler(int signum) {
    (void)signum;
    int saved_errno = errno; 
    // WNOHANG assicura che il padre non si blocchi se non ci sono figli morti
    while (waitpid(-1, NULL, WNOHANG) > 0); 
    errno = saved_errno;
}

//tutti e 4 gli handler non ritornano nulla 
//in tutti e 4 gli handler mettiamo (void)signum per evitare warning di variabile non usata quando facciamo -Wall -Wextra
//signum serve a distinguere quale segnale e' stato ricevuto.


//Main: Ciclo principale del coordinatore
int main() {
    int client_fd;
    struct sockaddr_in address; //struct sockaddr_in è una struttura che contiene informazioni sull'indirizzo di rete, come l'indirizzo IP e la porta. 
    // Viene utilizzata per specificare l'indirizzo del server o del client durante la creazione di socket e connessioni.
    
    int addrlen = sizeof(address);
    struct sigaction sa; //struct che possiede: 
    // -- sa_handler: puntatore alla funzione che gestisce il segnale
    // -- sa_flags: flag per modificare il comportamento del segnale
    


    // --- SETUP DEI SEGNALI ---
    memset(&sa, 0, sizeof(sa));
    
    sa.sa_handler = sigint_handler;
    sigaction(SIGINT, &sa, NULL);

    sa.sa_handler = sigpipe_handler;
    sigaction(SIGPIPE, &sa, NULL);

    // SA_RESTART evita che segnali innocui interrompano chiamate lente come wait()
    sa.sa_flags = SA_RESTART; 
    sa.sa_handler = sigalrm_handler;
    sigaction(SIGALRM, &sa, NULL);
    
    sa.sa_handler = sigchld_handler;
    sigaction(SIGCHLD, &sa, NULL);

    // --- CREAZIONE SOCKET ---
    server_fd = socket(AF_INET, SOCK_STREAM, 0);
    int opt = 1;
    setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    address.sin_family = AF_INET;
    address.sin_addr.s_addr = INADDR_ANY;
    address.sin_port = htons(PORTA);

    bind(server_fd, (struct sockaddr *)&address, sizeof(address));
    listen(server_fd, 10);

    printf("Coordinatore in ascolto sulla porta %d. Max Log: %d Bytes.\n", PORTA, MAX_LOG_SIZE);
    
    // Avvia il primo timer per la rotazione del log
    alarm(5);

    // --- CICLO PRINCIPALE ---
    while (server_running) {
        client_fd = accept(server_fd, (struct sockaddr *)&address, (socklen_t*)&addrlen);
        
        if (client_fd < 0) {
            // Se accept() fallisce perché è arrivato SIGINT, esci dal ciclo
            if (errno == EINTR) continue; 
            perror("Errore accept");
            continue;
        }

        pid_t pid = fork();

        if (pid == 0) {
            // ----------------------------------------------------------------
            // PROCESSO FIGLIO (Gestisce 1 Produttore)
            // ----------------------------------------------------------------
            close(server_fd); // Il figlio non ascolta nuove connessioni
            char buffer[256];
            
            while (1) {
                memset(buffer, 0, sizeof(buffer));
                int n = read(client_fd, buffer, sizeof(buffer) - 1);
                
                if (n <= 0) {
                    // Se n==0 il client ha chiuso in modo pulito (EOF).
                    // Inseriamo comunque il log DISCONNECT per completezza.
                    if (current_producer_id != -1) {
                        scrivi_log(current_producer_id, "\"DISCONNECT\"");
                    }
                    break;
                }

                // Parsing del messaggio "ID DATO"
                int id;
                char dato_str[64];
                if (sscanf(buffer, "%d %63s", &id, dato_str) == 2) {
                    current_producer_id = id; // Salviamo per l'handler SIGPIPE
                    scrivi_log(id, dato_str);
                    
                    // Inviamo un ACK. Se il client è disconnesso violentemente, 
                    // questa write() causerà un SIGPIPE al figlio.
                    write(client_fd, "OK\n", 3);
                }
            }
            close(client_fd);
            exit(EXIT_SUCCESS); 
            // ----------------------------------------------------------------
        } else {
            // PROCESSO PADRE
            close(client_fd); // Il padre delega il client al figlio
        }
    }

    // --- TERMINAZIONE CONTROLLATA (Gestione SIGINT) ---
    printf("\nSpegnimento... Attendo che i processi figli terminino di scrivere.\n");
    // Il padre aspetta la morte naturale di tutti i figli rimanenti
    while (wait(NULL) > 0); 
    
    printf("Chiusura completata.\n");
    return 0;
}