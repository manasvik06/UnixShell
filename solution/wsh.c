// Author:  Vojtech Aschenbrenner <asch@cs.wisc.edu>, Fall 2023
// Revised: John Shawger <shawgerj@cs.wisc.edu>, Spring 2024
// Revised: Vojtech Aschenbrenner <asch@cs.wisc.edu>, Fall 2024
// Revised: Leshna Balara <lbalara@cs.wisc.edu>, Spring 2025
// Revised: Pavan Thodima <thodima@cs.wisc.edu>, Spring 2026

#include "parser.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>

//for use with printing environment variables
extern char **environ;

char *get_variable(const char *var) {
  //look up env variable
  char *variable = getenv(var);
  return variable ? variable : ""; //if not found return empty string
}

/*
This is a helper function that helps us find the executable path for a command line
It returns a string path.
 */
static char *resolve_path(const char *command) {
  if (!command || command[0] == '\0')  //error checking
    return NULL;

  // if absolute path is given
  if (command[0] == '/') {
    if (access(command, X_OK) == 0)  //do we have permission to execute
      return strdup(command);        
    return NULL;                 
  }

  //find the path
  const char *path = getenv("PATH");
  if (!path || path[0] == '\0')
    path = "/bin";

  
  char *path_copy = strdup(path);
  if (!path_copy) {
    perror("malloc");            //if allocation fails
    exit(1);
  }

  //tokenize the path, to give us one directory at a time
  char *saveCommand = NULL;

  /*
    for each directory in PATH:
    build directory/command
    if executable:
        return it
        return NULL
   */
  for (char *directory = strtok_r(path_copy, ":", &saveCommand);
       directory != NULL;
       directory = strtok_r(NULL, ":", &saveCommand)) {

    size_t needed = strlen(directory) + 1 + strlen(command) + 1; //directory + "/" + command + '\0'
    char *candidate = malloc(needed); //allocate space
    if (!candidate) {
      perror("malloc");
      free(path_copy);
      exit(1);
    }

    snprintf(candidate, needed, "%s/%s", directory, command);

  
    if (access(candidate, X_OK) == 0) {
      free(path_copy);           
      return candidate;         
    }

    free(candidate);             //try next directory
  }

  free(path_copy);               
  return NULL;                  
}

//executing commands
static int execute_command(char **argv) {
  if (!argv || !argv[0])         //empty command
    return 0;

  pid_t pid = fork();            //create child process
  if (pid < 0) {
    perror("fork");
    exit(1);

  }

  if (pid == 0) {                
    char *exe = resolve_path(argv[0]);
    if (!exe) {
      fprintf(stderr, "%s: Command not found\n", argv[0]);

      fflush(stderr);
      free(exe);
      _exit(1);

    }

    execv(exe, argv);            //hand over execution to child

    
    fprintf(stderr, "%s: Command not found\n", argv[0]);
    fflush(stderr);
    free(exe);
    _exit(1);
  }

  //parent waits for child to finish
  int status;
  if (waitpid(pid, &status, 0) < 0) {
    perror("waitpid");          
    exit(1);
  }

  if (WIFEXITED(status))
    return WEXITSTATUS(status);
  return 1;
}


//implementing step 4
static int runBuiltInCommands(char **argv) {
  if (!argv || !argv[0]) return -1;

  //exit
  if (strcmp(argv[0], "exit") == 0) {
    exit(0);
  }

  //cd
  if (strcmp(argv[0], "cd") == 0) {
    const char *dest = NULL;

    if (argv[1] == NULL) {
      dest = getenv("HOME");
      if (!dest) {
        fprintf(stderr, "cd: HOME not set\n");
        return 1;
      }
    } else {
      dest = argv[1];
    }

    if (chdir(dest) != 0) {
      perror("cd");
      return 1;
    }
    return 0;
  }

  //env
  if (strcmp(argv[0], "env") == 0) {
    //env with no args: print all variables
    if (argv[1] == NULL) {
      for (char **e = environ; *e != NULL; e++) {
        printf("%s\n", *e);
      }
      return 0;
    }

    //env with args: set variables
    for (int i = 1; argv[i] != NULL; i++) {
      char *arg = argv[i];
      char *equalsSign = strchr(arg, '=');

      if (equalsSign) {
        *equalsSign = '\0';
        const char *var = arg;
        const char *val = equalsSign + 1;

        if (setenv(var, val, 1) != 0) {
          perror("setenv");
          *equalsSign = '=';
          return 1;
        }
        *equalsSign = '=';
      } else {
        if (setenv(arg, "", 1) != 0) {
          perror("setenv");
          return 1;
        }
      }
    }
    return 0;
  }

  return -1; //not a builtin
}


/** Function to help implement task 6 - Pipelines
 */

static int execute_pipeline(struct pipeline *pl) {
  int n = pl->num_commands;
  if (n <= 0) return 0; //invalid

  //just one command, we can use the execution we were using before
  if (n == 1) {
    int run = runBuiltInCommands(pl->commands[0].argv);
    if (run != -1) return run;
    return execute_command(pl->commands[0].argv);
  }

  //else we need n -1 pipes
  int pipes[127][2];
  for (int i = 0; i < n - 1; i++) {
    if (pipe(pipes[i]) < 0) {
      perror("pipe");
      exit(1);
    }
  }

  pid_t pids[128];

  for (int i = 0; i < n; i++) {
    pid_t pid = fork();
    if (pid < 0) {
      perror("fork");
      exit(1);
    }

    if (pid == 0) {
      //Child

      //if not first command, put input into previous pipe
      if (i > 0) {
        if (dup2(pipes[i - 1][0], STDIN_FILENO) < 0) {
          perror("dup2");
          fflush(stderr);
          _exit(1);
        }
      }

      //if not last command: hook stdout to this pipe write end
      if (i < n - 1) {
        if (dup2(pipes[i][1], STDOUT_FILENO) < 0) {
          perror("dup2");
          fflush(stderr);
          _exit(1);
        }
      }

      // Close all pipe file descriptors
      for (int k = 0; k < n - 1; k++) {
        close(pipes[k][0]);
        close(pipes[k][1]);
      }

      
      int run = runBuiltInCommands(pl->commands[i].argv);
      if (run != -1) {
        fflush(stdout);
        fflush(stderr);
        _exit(run);

      }

      // External command: resolve path and execv
      char **argv = pl->commands[i].argv;
      char *exe = resolve_path(argv[0]);
      if (!exe) {
        fprintf(stderr, "%s: Command not found\n", argv[0]);
        fflush(stderr);
        _exit(1);
      }
      execv(exe, argv);

     
      fprintf(stderr, "%s: Command not found\n", argv[0]);

      fflush(stderr);
      free(exe);
      _exit(1);
    }

    //Parent
    pids[i] = pid;
  }

  //parent closes all pipe file descriptors
  for (int i = 0; i < n - 1; i++) {
    close(pipes[i][0]);
    close(pipes[i][1]);
  }

  int last_status = 0;

  for (int i = 0; i < n; i++) {
    int status;
    pid_t done = waitpid(-1, &status, 0);
    if (done < 0) {
      perror("waitpid");
      exit(1);
    }

    if (done == pids[n - 1]) {
      if (WIFEXITED(status))
        last_status = WEXITSTATUS(status);
      else
        last_status = 1;
    }
  }

  return last_status;
}



int main(int argc, char **argv) {
  //read in file and assume interactive
  FILE *input = stdin;
  int interactive = isatty(STDIN_FILENO); //function that checks if the file descriptor is connected to a terminal

  int last_status = 0;

  //check for errors
  if (argc > 2) {
    fprintf(stderr, "Usage: %s [file]\n", argv[0]);
    exit(1);
  }

  //batch mode
  if (argc == 2) {
    interactive = 0;
    input = fopen(argv[1], "r"); //read from file
    if (!input){
      perror("fopen"); //error in openig file
      exit(1);
    }
  }

  char *line = NULL;
  size_t capacity = 0;  //setting up buffer

  while (1) {
    //setting up interactive mode, wsh> shows up immediately
    if (interactive) {          
      printf("wsh> ");
      fflush(stdout);            
    }

    ssize_t lineRead = getline(&line, &capacity, input);
    if (lineRead == -1){
      break; //reached EOF
    }

    //now we parse read lines into structs
    struct command_line *cl = parse_input(line);
    if (!cl){ //deal with empty lines
      continue;
    }

    //dealing with pipelines
    for (int i = 0; i < cl->num_pipelines; i++) {
      struct pipeline *pl = &cl->pipelines[i];

      //if pipeline has only one command, check builtins
      if (pl->num_commands == 1) {
        struct command *command = &pl->commands[0];
        int run = runBuiltInCommands(command->argv);
        if (run != -1) {
          last_status = run;
           //builtin was handled, do NOT fork/exec
          continue;
        }
      }

      //run the whole pipeline
      last_status = execute_pipeline(pl);
    }
    free_command_line(cl);  //free up memory
  }

  free(line);
  if (!interactive)
    fclose(input); //close file if in batch mode

  return last_status;
}
