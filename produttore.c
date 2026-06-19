#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h> //lo usiamo per close(),sleep(), read(), write()
#include <arpa/inet.h> //lo usiamo per sockaddr_in, inet_pton()
#include <time.h>

#define PORTA 8080 
//argcount: argument count, argvector: argument vector (array di stringhe) in pratica quante parole hai scritto da terminale compreso il nome del programma e quali sono
int main(int argcount, char *argvector[]) {
    if (argcount != 3) {
        printf("Uso: %s <ID_MITTENTE> <NUMERO_MESSAGGI>\n", argvector[0]);
        return -1; //questa parte blocca l'esecuzione se non hai passato i parametri corretti, altrimenti continua con il resto del codice
    }

    int id = atoi(argvector[1]); //convertiamo da stringa a intero l'ID del produttore (ascii to integer)
    int num_messaggi = atoi(argvector[2]); //stessa cosa per il numero di messaggi da inviare
//----------------CONNESSIONE AL SERVER----------------
    int sock = socket(AF_INET, SOCK_STREAM, 0); //crea un socket TCP (SOCK_STREAM) usando IPv4 (AF_INET)
    struct sockaddr_in server_address; //struttura per l'indirizzo del server a cui ci vogliamo connettere
    server_address.sin_family = AF_INET; // specifica che stiamo usando IPv4
    server_address.sin_port = htons(PORTA); //inverte l'ordine dei byte per la porta (htons = host to network short) convertiamo i byte da little endian a big endian, perché le reti usano big endian e il nostro sistema potrebbe essere little endian
    inet_pton(AF_INET, "127.0.0.1", &server_address.sin_addr); //converte l'indirizzo IP da stringa a formato binario e lo memorizza in server_address.sin_addr
//in pratica creiamo il socket e prepariamo la struttura dell'indirizzo del server con cui vogliamo comunicare, specificando che è un socket TCP e che vogliamo connetterci a localhost sulla porta 8080

    if (connect(sock, (struct sockaddr *)&server_address, sizeof(server_address)) < 0) { //i parametri di conncet sono: il socket, l'indirizzo del server (castato a struct sockaddr*), e la dimensione dell'indirizzo. 
        perror("Connessione fallita");
        return -1;
    }// connect() stabilisce la connessione con il server, se fallisce stampa un errore e termina il programma
//----------------INVIO MESSAGGI----------------
    srand(time(NULL) ^ id); // Seme casuale unico per ogni produttore

    for (int i = 0; i < num_messaggi; i++)// ciclo per inviare il numero di messaggi specificato 
    {
        int dato = rand() % 1000; //genera un numero casuale tra 0 e 999 per simulare il dato da inviare al server

        char buffer[128];
        snprintf(buffer, sizeof(buffer), "%d %d\n", id, dato);// scriviamo nel buffer il messaggio da inviare al server, formato come "ID DATO\n"
        
        // Invio dei dati
        write(sock, buffer, strlen(buffer));
        printf("[Produttore %d] Inviato: %d\n", id, dato);

        // Attesa dell'ACK dal server
        char ack[16];
        int n = read(sock, ack, sizeof(ack));
        if (n <= 0) {
            printf("[Produttore %d] Il server ha chiuso la connessione.\n", id);
            break;
        }

        sleep(1); // Pausa di 1 secondo tra gli invii
    }

    close(sock);
    return 0;
}


